#include "match.h"

#include <stdlib.h>
#include <string.h>

void match_start(Match *m, const Map *map, Faction f0, Faction f1, RollFn roll, void *roll_ctx)
{
    memset(m, 0, sizeof(*m));
    game_init(&m->g, map, f0, f1);
    m->next_seq = 1;
    m->roll = roll;
    m->roll_ctx = roll_ctx;
}

/* 配發 seq、套用到 server 的狀態、加進要廣播的清單 */
static void emit(Match *m, EventList *out, Event ev)
{
    ev.seq = m->next_seq++;
    apply_event(&m->g, &ev);
    out->ev[out->n++] = ev;
}

static void emit_game_over(Match *m, EventList *out, int winner, OverReason reason)
{
    Event ev = {.type = EV_GAME_OVER, .winner_seat = winner, .reason = reason, .splash = -1};
    emit(m, out, ev);
}

/* 每個動作之後：全滅（或斬首模式下指揮官陣亡）→ 結束；雙方都動完 → 回合結算；打滿回合 → 比擊殺分 */
static void after_action(Match *m, EventList *out)
{
    int w0 = seat_wiped_out(&m->g, 0), w1 = seat_wiped_out(&m->g, 1);
    if (w0 || w1) { /* 自爆可能同時炸光雙方：算平手 */
        emit_game_over(m, out, w0 && w1 ? -1 : w0 ? 1 : 0, OVER_WIPEOUT);
        return;
    }
    if (m->g.mode == MODE_DECAP) { /* 斬首：指揮官倒下就輸 */
        int c0 = commander_of(&m->g, 0), c1 = commander_of(&m->g, 1);
        int d0 = c0 >= 0 && !unit_alive(&m->g.units[c0]), d1 = c1 >= 0 && !unit_alive(&m->g.units[c1]);
        if (d0 || d1) {
            emit_game_over(m, out, d0 && d1 ? -1 : d0 ? 1 : 0, OVER_COMMANDER);
            return;
        }
    }

    if (!game_round_over(&m->g))
        return;

    int score[NUM_SEATS];
    round_scores(&m->g, score);
    int finished = m->g.round;
    Event r = {.type = EV_ROUND, .round = finished, .score0 = score[0], .score1 = score[1], .splash = -1};
    emit(m, out, r);

    if (finished >= MAX_ROUNDS) {
        int t0 = score[0] + kill_points(&m->g, 0), t1 = score[1] + kill_points(&m->g, 1);
        int winner = t0 > t1 ? 0 : t1 > t0 ? 1 : -1;
        emit_game_over(m, out, winner, OVER_ROUNDS);
    }
}

static int roll_dice(Match *m, Dice d)
{
    int total = d.bonus;
    for (int i = 0; i < d.n; i++)
        total += m->roll(m->roll_ctx, d.sides);
    return total;
}

/* 命運骰：擲一顆 d6 加上修正（fate_bonus），結果放在 ev.need（1–6）
 *   - 優勢擲兩次取高、劣勢擲兩次取低（標記、掩體、盾牆）
 *   - 綠皮怒氣：每次啟動的第一次攻擊擲出大失誤，自動重擲一次
 *   - 1 大失誤（沒有傷害，接著由 attack_followup 決定出什麼糗）、2–3 普通、4–5 重擊、6 爆擊加擊退
 *   - 傷害加成與減免交給共用規則，client 拿到的是最後的數字 */
static Event resolve_attack(Match *m, int attacker, int target, AttackKind kind)
{
    const GameState *g = &m->g;
    int seat = seat_of_unit(attacker);
    int rage = g->faction[seat] == FAC_GREENSKIN && g->active_unit == attacker && g->shots + g->melees == 0;
    Event ev = {.type = EV_ATTACK, .unit = attacker, .target = target, .kind = kind, .splash = -1};
    int bonus = fate_bonus(g, attacker, target, kind);
    int mode = attack_mode(g, attacker, target, kind);
    ev.roll = m->roll(m->roll_ctx, FATE_SIDES);
    int eff = ev.roll;
    if (mode != 0) {
        ev.roll2 = m->roll(m->roll_ctx, FATE_SIDES);
        eff = mode > 0 ? (ev.roll > ev.roll2 ? ev.roll : ev.roll2) : (ev.roll < ev.roll2 ? ev.roll : ev.roll2);
    }
    if (rage && eff + bonus <= 1) {
        ev.reroll = m->roll(m->roll_ctx, FATE_SIDES);
        eff = ev.reroll;
    }
    int fate = eff + bonus;
    ev.need = fate < 1 ? 1 : fate > FATE_SIDES ? FATE_SIDES : fate;
    ev.hit = ev.need > 1;
    if (ev.hit) {
        const UnitStats *st = stats_of(&g->units[attacker]);
        int rolled = roll_dice(m, kind == ATK_SHOOT ? st->shoot_dmg : st->melee_dmg);
        ev.dmg = final_damage(g, attacker, target, kind, fate_damage(ev.need, rolled));
        if (kind == ATK_MELEE)
            ev.splash = cleave_target(g, attacker, target);
    }
    return ev;
}

static int cheb(int ax, int ay, int bx, int by)
{
    int dx = abs(ax - bx), dy = abs(ay - by);
    return dx > dy ? dx : dy;
}

/* 把 unit 往 (sx,sy) 推 steps 格：一路沒擋就移動；撞到山、邊緣、別人就停在前一格並受傷；掉進河裡淘汰 */
static Event make_knock(const GameState *g, int unit, int sx, int sy, int steps)
{
    const Unit *t = &g->units[unit];
    int x = t->x, y = t->y;
    Event k = {.type = EV_KNOCK, .unit = unit, .target = -1, .aux = KNOCK_MOVED, .splash = -1};
    for (int s = 0; s < steps; s++) {
        int nx = x + sx, ny = y + sy, other;
        if (nx < 0 || ny < 0 || nx >= MAP_W || ny >= MAP_H || g->map.tiles[ny][nx] == TILE_MOUNTAIN) {
            k.aux = KNOCK_WALL;
            k.amount = KNOCK_DAMAGE;
            break;
        }
        if ((other = unit_at(g, nx, ny)) >= 0 && other != unit) {
            k.aux = KNOCK_UNIT;
            k.target = other;
            k.amount = KNOCK_DAMAGE;
            break;
        }
        x = nx;
        y = ny;
        if (g->map.tiles[ny][nx] == TILE_RIVER) {
            k.aux = KNOCK_DROWN;
            break;
        }
    }
    k.x = x;
    k.y = y;
    return k;
}

/* 從 a 往 b 的方向（取差距大的那一軸）；重疊時用 fallback_seat 決定往哪邊 */
static void push_dir(const Unit *a, const Unit *b, int *sx, int *sy)
{
    int dx = b->x - a->x, dy = b->y - a->y;
    *sx = *sy = 0;
    if (abs(dx) >= abs(dy) && dx != 0)
        *sx = dx > 0 ? 1 : -1;
    else if (dy != 0)
        *sy = dy > 0 ? 1 : -1;
    else
        *sx = a->owner_seat == 0 ? 1 : -1;
}

/* 攻擊之後（攻擊事件已經套用）：
 *   大失誤 → 糗事（滑倒會滑一格、打到的隊友會被打飛一格，所以後面可能再接一則擊飛）
 *   命運值 5、6 → 擊飛 1、2 格
 * 每一步產生的事件都要跟共用規則 apply_event 裡 followup 的判斷一致 */
static void attack_followup(Match *m, EventList *out, const Event *atk)
{
    const GameState *g = &m->g;
    const Unit *a = &g->units[atk->unit];
    if (!atk->hit) {
        Event f = {.type = EV_FUMBLE, .unit = atk->unit, .target = atk->unit, .aux = FUMBLE_SLIP,
                   .amount = FUMBLE_SLIP_DAMAGE, .splash = -1};
        int kind = m->roll(m->roll_ctx, 3) - 1;
        int cand[NUM_UNITS], n = 0;
        if (kind == FUMBLE_ALLY) { /* 旁邊的隊友吃 1.5 倍的這一擊 */
            for (int i = 0; i < NUM_UNITS; i++)
                if (i != atk->unit && unit_alive(&g->units[i]) && g->units[i].owner_seat == a->owner_seat &&
                    abs(g->units[i].x - a->x) + abs(g->units[i].y - a->y) == 1)
                    cand[n++] = i;
            if (n) {
                const UnitStats *st = stats_of(a);
                int rolled = roll_dice(m, atk->kind == ATK_SHOOT ? st->shoot_dmg : st->melee_dmg);
                f.aux = FUMBLE_ALLY;
                f.target = cand[m->roll(m->roll_ctx, n) - 1];
                f.amount = rolled + (rolled + 1) / 2;
            }
        } else if (kind == FUMBLE_THROW) { /* 武器飛出去：2 格內隨機一人，敵我不分 */
            for (int i = 0; i < NUM_UNITS; i++)
                if (i != atk->unit && unit_alive(&g->units[i]) && cheb(g->units[i].x, g->units[i].y, a->x, a->y) <= 2)
                    cand[n++] = i;
            if (n) {
                f.aux = FUMBLE_THROW;
                f.target = cand[m->roll(m->roll_ctx, n) - 1];
                f.amount = FUMBLE_THROW_DAMAGE;
            }
        }
        emit(m, out, f); /* 找不到可以波及的人就是滑倒 */
        if (f.aux == FUMBLE_SLIP && unit_alive(&g->units[atk->unit])) {
            static const int dx[] = {1, -1, 0, 0}, dy[] = {0, 0, 1, -1};
            int d = m->roll(m->roll_ctx, 4) - 1; /* 往隨機方向滑一格 */
            emit(m, out, make_knock(g, atk->unit, dx[d], dy[d], 1));
        } else if (f.aux == FUMBLE_ALLY && unit_alive(&g->units[f.target])) {
            int sx, sy;
            push_dir(a, &g->units[f.target], &sx, &sy);
            emit(m, out, make_knock(g, f.target, sx, sy, 1));
        }
        return;
    }
    const Unit *t = &g->units[atk->target];
    if (atk->need < 5 || !unit_alive(t))
        return;
    int sx, sy;
    push_dir(a, t, &sx, &sy);
    emit(m, out, make_knock(g, atk->target, sx, sy, atk->need >= FATE_SIDES ? 2 : 1));
}

static Event resolve_skill(Match *m, int unit, int target)
{
    const GameState *g = &m->g;
    Event ev = {.type = EV_SKILL, .unit = unit, .target = target, .aux = -1, .splash = -1};
    switch (stats_of(&g->units[unit])->skill) {
    case SK_EXPLODE:
        ev.amount = roll_dice(m, EXPLODE_DICE);
        break;
    case SK_DRAIN:
        ev.amount = roll_dice(m, DRAIN_DICE);
        ev.aux = drain_heal_target(g, unit);
        break;
    default:
        break;
    }
    return ev;
}

ErrCode match_command(Match *m, int seat, const Cmd *c, EventList *out)
{
    GameState *g = &m->g;
    ErrCode e;
    Event ev = {.splash = -1};
    out->n = 0;

    switch (c->type) {
    case CMD_ACTIVATE:
        if ((e = validate_activate(g, seat, c->unit)) != OK)
            return e;
        ev.type = EV_ACTIVATE;
        ev.unit = c->unit;
        break;

    case CMD_MOVE:
        if ((e = validate_move(g, seat, c->unit, c->x, c->y)) != OK)
            return e;
        ev.type = EV_MOVE;
        ev.unit = c->unit;
        ev.x = c->x;
        ev.y = c->y;
        break;

    case CMD_SHOOT:
        if ((e = validate_shoot(g, seat, c->unit, c->target)) != OK)
            return e;
        ev = resolve_attack(m, c->unit, c->target, ATK_SHOOT);
        break;

    case CMD_MELEE:
        if ((e = validate_melee(g, seat, c->unit, c->target)) != OK)
            return e;
        ev = resolve_attack(m, c->unit, c->target, ATK_MELEE);
        break;

    case CMD_CHARGE:
        /* 衝鋒 = 移動（移動力 +2）接一次近戰，用一則事件一起送，client 不會看到只做一半的狀態。
         * 近戰的門檻與優勢跟站在哪裡無關，所以先擲再移動也一樣 */
        if ((e = validate_charge(g, seat, c->unit, c->target, c->x, c->y)) != OK)
            return e;
        ev = resolve_attack(m, c->unit, c->target, ATK_MELEE);
        ev.type = EV_CHARGE;
        ev.x = c->x;
        ev.y = c->y;
        break;

    case CMD_AIM:
        if ((e = validate_aim(g, seat, c->unit)) != OK)
            return e;
        ev.type = EV_AIM;
        ev.unit = c->unit;
        break;

    case CMD_HEAL:
        if ((e = validate_heal(g, seat, c->unit, c->target)) != OK)
            return e;
        ev.type = EV_HEAL;
        ev.unit = c->unit;
        ev.target = c->target;
        ev.amount = roll_dice(m, HEAL_DICE);
        break;

    case CMD_MARK:
        if ((e = validate_mark(g, seat, c->unit, c->target)) != OK)
            return e;
        ev.type = EV_MARK;
        ev.unit = c->unit;
        ev.target = c->target;
        break;

    case CMD_SKILL:
        if ((e = validate_skill(g, seat, c->unit, c->target)) != OK)
            return e;
        ev = resolve_skill(m, c->unit, c->target);
        break;

    case CMD_END_ACTIVATION:
        if ((e = validate_end(g, seat, c->unit)) != OK)
            return e;
        ev.type = EV_END_ACT;
        ev.unit = c->unit;
        break;

    case CMD_PASS:
        if ((e = validate_pass(g, seat)) != OK)
            return e;
        ev.type = EV_PASS;
        break;

    default:
        return E_BAD_STATE;
    }

    emit(m, out, ev);
    if (ev.type == EV_ATTACK || ev.type == EV_CHARGE)
        attack_followup(m, out, &ev);
    after_action(m, out);
    return OK;
}

void match_timeout(Match *m, EventList *out)
{
    out->n = 0;
    if (m->g.over)
        return;
    int u = timeout_unit(&m->g);
    Event ev = {.splash = -1};
    if (u >= 0) {
        ev.type = EV_TIMEOUT;
        ev.unit = u;
    } else if (m->g.counter) {
        ev.type = EV_PASS; /* 反擊的機會逾時：當作放棄 */
    } else {
        return;
    }
    emit(m, out, ev);
    after_action(m, out);
}

void match_forfeit(Match *m, int loser_seat, OverReason reason, EventList *out)
{
    out->n = 0;
    if (m->g.over)
        return;
    emit_game_over(m, out, 1 - loser_seat, reason);
}

int roll_rand_r(void *ctx, int sides)
{
    return rand_r((unsigned int *)ctx) % sides + 1;
}
