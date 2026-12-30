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
    Event ev = {.type = EV_GAME_OVER, .winner_seat = winner, .reason = reason};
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
    Event r = {.type = EV_ROUND, .round = finished, .score0 = score[0], .score1 = score[1]};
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

#define D(n, s, b) ((Dice){n, s, b})

/* 擲命中：d20 + 攻擊加值 對 目標 AC；優勢劣勢擲兩顆；擲 1 沒中、擲 20 爆擊（傷害骰再擲一次，加值只算一次）。
 * 結果寫進 ev 的 roll/roll2/need/hit/dmg。g 是擲骰當下的狀態（號令、隱身這些加成看它）。 */
static void roll_hit(Match *m, const GameState *g, int attacker, int target, AttackKind kind, Dice d, int double_dice,
                     Event *ev)
{
    ev->need = hit_need(g, attacker, target, kind);
    int mode = attack_mode(g, attacker, target, kind);
    ev->roll = m->roll(m->roll_ctx, DICE_SIDES);
    ev->roll2 = 0;
    int eff = ev->roll;
    if (mode != 0) {
        ev->roll2 = m->roll(m->roll_ctx, DICE_SIDES);
        eff = mode > 0 ? (ev->roll > ev->roll2 ? ev->roll : ev->roll2) : (ev->roll < ev->roll2 ? ev->roll : ev->roll2);
    }
    ev->hit = eff == DICE_SIDES || (eff != 1 && eff >= ev->need);
    ev->dmg = 0;
    if (!ev->hit)
        return;
    Dice extra = d;
    extra.bonus = 0;
    int rolled = roll_dice(m, d);
    if (double_dice)
        rolled += roll_dice(m, extra); /* 背刺 */
    if (eff == DICE_SIDES)
        rolled += roll_dice(m, extra); /* 爆擊 */
    ev->dmg = final_damage(g, attacker, target, rolled);
}

/* 基本攻擊（也是藉機攻擊） */
static Event resolve_attack(Match *m, int attacker, int target, AttackKind kind)
{
    Event ev = {.type = EV_ATTACK, .unit = attacker, .target = target, .kind = kind};
    roll_hit(m, &m->g, attacker, target, kind, stats_of(&m->g.units[attacker])->dmg, 0, &ev);
    return ev;
}

/* ---- 技能 ----
 * 先在一份複本上把效果一個一個算出來、邊算邊套用（後面的效果看得到前面的結果，例如推退撞人），
 * 算完才知道總共幾則，再送 EV_SKILL（帶則數）加上這些 EV_EFFECT。 */
#define MAX_FX 48
typedef struct {
    GameState sc; /* 複本 */
    Event ev[MAX_FX];
    int n;
} Fx;

static void fx_add(Fx *f, Event e)
{
    if (f->n >= MAX_FX)
        return;
    e.type = EV_EFFECT;
    f->ev[f->n++] = e;
    apply_event(&f->sc, &e);
}

static void fx_damage(Fx *f, int target, int amount)
{
    if (amount > 0 && unit_alive(&f->sc.units[target]))
        fx_add(f, (Event){.effect = EFF_DAMAGE, .target = target, .amount = amount});
}

static void fx_status(Fx *f, int target, Status st, int value)
{
    if (unit_alive(&f->sc.units[target]))
        fx_add(f, (Event){.effect = EFF_STATUS, .target = target, .aux = st, .amount = value});
}

static void fx_heal(Fx *f, int target, int amount)
{
    if (unit_alive(&f->sc.units[target]))
        fx_add(f, (Event){.effect = EFF_HEAL, .target = target, .amount = amount});
}

static void fx_move(Fx *f, int target, int x, int y)
{
    fx_add(f, (Event){.effect = EFF_MOVE, .target = target, .x = x, .y = y});
}

/* 擲命中；回傳是否命中 */
static int fx_hit(Match *m, Fx *f, int attacker, int target, AttackKind kind, Dice d, int double_dice)
{
    Event e = {.effect = EFF_HIT, .target = target};
    roll_hit(m, &f->sc, attacker, target, kind, d, double_dice, &e);
    e.amount = e.dmg;
    fx_add(f, e);
    return e.hit;
}

/* 範圍傷害：不擲命中，但王國聖甲照樣減 */
static void fx_area_damage(Match *m, Fx *f, int target, Dice d)
{
    fx_damage(f, target, final_damage(&f->sc, -1, target, roll_dice(m, d)));
}

/* 把 target 從 (fx,fy) 的方向推 steps 格：撞牆、撞人受傷，掉河淘汰 */
static void fx_push(Fx *f, int target, int fx, int fy, int steps)
{
    if (!unit_alive(&f->sc.units[target]))
        return;
    int x, y, hit, drown;
    push_result(&f->sc, target, fx, fy, steps, &x, &y, &hit, &drown);
    const Unit *t = &f->sc.units[target];
    if (x != t->x || y != t->y)
        fx_move(f, target, x, y);
    if (drown) {
        fx_damage(f, target, 999);
        return;
    }
    if (hit == -2) {
        fx_damage(f, target, PUSH_DAMAGE);
    } else if (hit >= 0) {
        fx_damage(f, target, PUSH_DAMAGE);
        fx_damage(f, hit, PUSH_DAMAGE);
    }
}

/* 是不是敵人（對 unit 來說） */
static int foe(const GameState *g, int unit, int t)
{
    return g->units[t].owner_seat != g->units[unit].owner_seat;
}

static void resolve_skill(Match *m, int unit, int slot, int x, int y, Fx *f)
{
    f->sc = m->g;
    f->sc.expect = 1000; /* 複本上套用效果時不要自動結束啟動 */
    f->n = 0;
    GameState *g = &f->sc;
    const Unit *u = &g->units[unit];
    int ux = u->x, uy = u->y;
    int t = unit_at(g, x, y);
    int list[NUM_UNITS];
    int n = skill_targets(&m->g, unit, slot, x, y, list); /* 範圍用施放前的位置算 */
    Dice base = stats_of(u)->dmg;

    switch (unit_skill(u, slot)) {
    case SK_SHIELD_BASH:
        if (fx_hit(m, f, unit, t, ATK_MELEE, base, 0)) {
            fx_push(f, t, ux, uy, 2);
            fx_status(f, t, ST_PRONE, 1);
        }
        break;
    case SK_TAUNT:
        for (int i = 0; i < n; i++)
            fx_status(f, list[i], ST_TAUNT, unit + 1);
        break;
    case SK_FIRE_ARROW:
        if (fx_hit(m, f, unit, t, ATK_SHOOT, base, 0))
            fx_status(f, t, ST_BURN, 2);
        break;
    case SK_PIERCE_SHOT:
        for (int i = 0; i < n; i++)
            fx_hit(m, f, unit, list[i], ATK_SHOOT, D(1, 8, 0), 0);
        break;
    case SK_HEAL:
    case SK_ROT_HEAL:
        fx_heal(f, t, roll_dice(m, D(1, 8, 4)));
        break;
    case SK_HOLY_LIGHT:
        for (int i = 0; i < n; i++) {
            if (foe(g, unit, list[i]))
                fx_area_damage(m, f, list[i], D(2, 6, 0));
            else
                fx_heal(f, list[i], roll_dice(m, D(1, 4, 0)));
        }
        break;
    case SK_MARK:
        fx_status(f, t, ST_MARK, 1);
        break;
    case SK_TUMBLE:
        fx_move(f, unit, x, y);
        fx_status(f, unit, ST_HIDDEN, 2);
        break;
    case SK_QUAKE:
        for (int i = 0; i < n; i++) {
            fx_area_damage(m, f, list[i], D(1, 6, 0));
            fx_status(f, list[i], ST_PRONE, 1);
        }
        break;
    case SK_COMMAND:
        fx_status(f, t, ST_BUFF, 1);
        break;
    case SK_SHIELD_WALL:
        fx_status(f, unit, ST_WALL, 1);
        break;
    case SK_GUARD:
        fx_status(f, unit, ST_GUARD, 1);
        break;
    case SK_BLAST:
    case SK_FIREBALL:
        for (int i = 0; i < n; i++) {
            fx_area_damage(m, f, list[i], D(2, 6, 0));
            fx_status(f, list[i], ST_BURN, 2);
        }
        break;
    case SK_SCATTER:
        for (int i = 0; i < n; i++) {
            fx_area_damage(m, f, list[i], D(1, 8, 0));
            fx_push(f, list[i], ux, uy, 1);
        }
        break;
    case SK_FROST:
        for (int i = 0; i < n; i++) {
            fx_area_damage(m, f, list[i], D(1, 4, 0));
            fx_status(f, list[i], ST_SLOW, 2);
        }
        break;
    case SK_THUNDER:
        fx_hit(m, f, unit, t, ATK_SHOOT, D(2, 8, 0), 0);
        break;
    case SK_WARCRY:
        for (int i = 0; i < n; i++)
            fx_status(f, list[i], ST_RALLY, 1);
        break;
    case SK_RUSH: {
        /* 沿直線衝到第一個人前面；是敵人就撞上去 */
        unsigned char mark[MAP_H][MAP_W];
        skill_tiles(&m->g, unit, slot, x, y, mark);
        int dx = (x > ux) - (x < ux), dy = (y > uy) - (y < uy);
        int cx = ux, cy = uy, hit = -1;
        for (int k = 1; k <= SKILLS[SK_RUSH].range; k++) {
            int nx = ux + dx * k, ny = uy + dy * k;
            if (!in_bounds(nx, ny))
                break;
            int who = unit_at(g, nx, ny);
            if (who >= 0) {
                hit = who;
                break;
            }
            if (TILE_MOVE_COST[g->map.tiles[ny][nx]] <= 0)
                break; /* 衝不過河、山照樣可以爬（花移動力的規則不適用衝鋒） */
            cx = nx;
            cy = ny;
        }
        if (cx != ux || cy != uy)
            fx_move(f, unit, cx, cy);
        if (hit >= 0 && targetable(g, u->owner_seat, hit) &&
            fx_hit(m, f, unit, hit, ATK_MELEE, D(1, 12, 4), 0))
            fx_push(f, hit, cx, cy, 1);
        break;
    }
    case SK_THROW_AXE:
        fx_hit(m, f, unit, t, ATK_SHOOT, D(1, 6, 2), 0);
        break;
    case SK_FRENZY: {
        Dice d = base;
        d.bonus += roll_dice(m, D(1, 6, 0)); /* 多一顆 d6 */
        fx_hit(m, f, unit, t, ATK_MELEE, d, 0);
        fx_damage(f, unit, 2);
        break;
    }
    case SK_OIL:
        for (int i = 0; i < n; i++)
            fx_status(f, list[i], ST_PRONE, 1);
        break;
    case SK_EXPLODE:
        for (int i = 0; i < n; i++)
            fx_area_damage(m, f, list[i], D(2, 6, 2));
        fx_damage(f, unit, 999);
        break;
    case SK_THROW_ROCK:
        fx_hit(m, f, unit, t, ATK_SHOOT, D(2, 6, 0), 0);
        break;
    case SK_HURL:
        if (fx_hit(m, f, unit, t, ATK_MELEE, D(2, 6, 0), 0)) {
            fx_push(f, t, ux, uy, 2);
            fx_status(f, t, ST_PRONE, 1);
        }
        break;
    case SK_CHAIN: {
        fx_area_damage(m, f, t, D(2, 6, 0));
        int bounces = 0;
        for (int i = 0; i < NUM_UNITS && bounces < 2; i++) {
            const Unit *v = &g->units[i];
            if (i == t || !unit_alive(v) || !foe(g, unit, i) ||
                distance(v->x, v->y, g->units[t].x, g->units[t].y) > 2)
                continue;
            fx_area_damage(m, f, i, D(1, 6, 0));
            bounces++;
        }
        break;
    }
    case SK_MIASMA:
        for (int i = 0; i < n; i++) {
            fx_area_damage(m, f, list[i], D(1, 4, 0));
            fx_status(f, list[i], ST_POISON, 3);
        }
        break;
    case SK_VOMIT:
        for (int i = 0; i < n; i++)
            fx_status(f, list[i], ST_POISON, 3);
        break;
    case SK_DEVOUR: {
        Event e = {.effect = EFF_HIT, .target = t};
        roll_hit(m, g, unit, t, ATK_MELEE, D(2, 6, 0), 0, &e);
        e.amount = e.dmg;
        fx_add(f, e);
        if (e.hit)
            fx_heal(f, unit, e.dmg);
        break;
    }
    case SK_STEALTH:
        fx_status(f, unit, ST_HIDDEN, 2);
        break;
    case SK_BACKSTAB:
        fx_hit(m, f, unit, t, ATK_MELEE, base, 1);
        break;
    case SK_POISON_RAIN:
        for (int i = 0; i < n; i++) {
            fx_area_damage(m, f, list[i], D(1, 6, 0));
            fx_status(f, list[i], ST_POISON, 2);
        }
        break;
    case SK_PIN:
        if (fx_hit(m, f, unit, t, ATK_SHOOT, D(1, 4, 0), 0))
            fx_status(f, t, ST_ROOT, 1);
        break;
    default:
        break;
    }
}

/* 移動：先處理離開時的藉機攻擊（EV_REACT 宣告幾則），人還活著才真的移動，
 * 移動後走進守備範圍的再被打（這部分 client 套用 EV_MOVE 時自己算得出幾則） */
static void do_move(Match *m, int unit, int x, int y, EventList *out)
{
    int list[NUM_UNITS];
    int n = reactions_leaving(&m->g, unit, x, y, list);
    if (n > 0) {
        emit(m, out, (Event){.type = EV_REACT, .unit = unit, .x = x, .y = y, .amount = n});
        for (int i = 0; i < n && unit_alive(&m->g.units[unit]); i++)
            emit(m, out, resolve_attack(m, list[i], unit, ATK_MELEE));
        if (!unit_alive(&m->g.units[unit]))
            return;
    }
    const Unit *u = &m->g.units[unit];
    int fx = u->x, fy = u->y;
    emit(m, out, (Event){.type = EV_MOVE, .unit = unit, .x = x, .y = y});
    n = reactions_entering(&m->g, unit, fx, fy, list);
    for (int i = 0; i < n && unit_alive(&m->g.units[unit]); i++)
        emit(m, out, resolve_attack(m, list[i], unit, ATK_MELEE));
}

ErrCode match_command(Match *m, int seat, const Cmd *c, EventList *out)
{
    GameState *g = &m->g;
    ErrCode e;
    out->n = 0;

    switch (c->type) {
    case CMD_ACTIVATE:
        if ((e = validate_activate(g, seat, c->unit)) != OK)
            return e;
        emit(m, out, (Event){.type = EV_ACTIVATE, .unit = c->unit});
        break;
    case CMD_MOVE:
        if ((e = validate_move(g, seat, c->unit, c->x, c->y)) != OK)
            return e;
        do_move(m, c->unit, c->x, c->y, out);
        break;
    case CMD_SHOOT:
        if ((e = validate_shoot(g, seat, c->unit, c->target)) != OK)
            return e;
        emit(m, out, resolve_attack(m, c->unit, c->target, ATK_SHOOT));
        break;
    case CMD_MELEE:
        if ((e = validate_melee(g, seat, c->unit, c->target)) != OK)
            return e;
        emit(m, out, resolve_attack(m, c->unit, c->target, ATK_MELEE));
        break;
    case CMD_SKILL: {
        if ((e = validate_skill(g, seat, c->unit, c->slot, c->x, c->y)) != OK)
            return e;
        static _Thread_local Fx f; /* 很大，不放在堆疊上；不同房間的執行緒會同時進來，所以每個執行緒一份 */
        resolve_skill(m, c->unit, c->slot, c->x, c->y, &f);
        emit(m, out, (Event){.type = EV_SKILL, .unit = c->unit, .aux = c->slot, .x = c->x, .y = c->y, .amount = f.n});
        for (int i = 0; i < f.n; i++)
            emit(m, out, f.ev[i]);
        break;
    }
    case CMD_END_ACTIVATION:
        if ((e = validate_end(g, seat, c->unit)) != OK)
            return e;
        emit(m, out, (Event){.type = EV_END_ACT, .unit = c->unit});
        break;
    default:
        return E_BAD_STATE;
    }
    after_action(m, out);
    return OK;
}
void match_timeout(Match *m, EventList *out)
{
    out->n = 0;
    if (m->g.over)
        return;
    int u = timeout_unit(&m->g);
    if (u < 0)
        return;
    emit(m, out, (Event){.type = EV_TIMEOUT, .unit = u});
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
