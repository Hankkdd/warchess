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

/* 擲命中與傷害（第三版：d20 + 攻擊加值 對 目標 AC）：
 *   - 優勢擲兩次取高、劣勢擲兩次取低（標記、掩體、遠距離）
 *   - 擲 1 一定沒中；擲 20 一定命中而且爆擊：傷害骰擲兩次（加值只算一次）
 *   - 傷害加成與減免交給共用規則的 final_damage，client 拿到的是最後的數字 */
static Event resolve_attack(Match *m, int attacker, int target, AttackKind kind)
{
    const GameState *g = &m->g;
    Event ev = {.type = EV_ATTACK, .unit = attacker, .target = target, .kind = kind, .splash = -1};
    ev.need = hit_need(g, attacker, target, kind);
    int mode = attack_mode(g, attacker, target, kind);
    ev.roll = m->roll(m->roll_ctx, DICE_SIDES);
    int eff = ev.roll;
    if (mode != 0) {
        ev.roll2 = m->roll(m->roll_ctx, DICE_SIDES);
        eff = mode > 0 ? (ev.roll > ev.roll2 ? ev.roll : ev.roll2) : (ev.roll < ev.roll2 ? ev.roll : ev.roll2);
    }
    ev.hit = eff == DICE_SIDES || (eff != 1 && eff >= ev.need);
    if (ev.hit) {
        const UnitStats *st = stats_of(&g->units[attacker]);
        Dice d = kind == ATK_SHOOT ? st->shoot_dmg : st->melee_dmg;
        int rolled = roll_dice(m, d);
        if (eff == DICE_SIDES) { /* 爆擊：再擲一次傷害骰（不加加值） */
            Dice extra = d;
            extra.bonus = 0;
            rolled += roll_dice(m, extra);
        }
        ev.dmg = final_damage(g, attacker, target, kind, rolled);
        if (kind == ATK_MELEE)
            ev.splash = cleave_target(g, attacker, target);
    }
    return ev;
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
