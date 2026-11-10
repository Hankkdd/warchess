#include "bot.h"

#include <stdlib.h>

/* 簡單但合法、而且會用所有能力的 bot：
 *   能用技能就用（條件寫在 try_skill），再來能近戰就近戰、能射就射血最少的，
 *   不然往據點或敵人走，走不了就結束。給測試與平衡模擬用，也是「對電腦」的對手。 */

static Cmd mk(CmdType t, int unit)
{
    return (Cmd){.type = t, .unit = unit};
}

static Cmd with_target(CmdType t, int unit, int target)
{
    Cmd c = mk(t, unit);
    c.target = target;
    return c;
}

static int enemy_of(const GameState *g, int seat, int i)
{
    return seat_of_unit(i) != seat && unit_alive(&g->units[i]);
}

static int cheb(int x1, int y1, int x2, int y2)
{
    int dx = abs(x1 - x2), dy = abs(y1 - y2);
    return dx > dy ? dx : dy;
}

/* 離 (x,y) 最近的「目標」距離：還不是我方的據點，或敵人 */
static int goal_distance(const GameState *g, int seat, int x, int y, int want_objective)
{
    int best = 1000;
    if (want_objective) {
        for (int i = 0; i < g->map.obj_n; i++)
            if (objective_owner(g, i) != seat) {
                int d = distance(x, y, g->map.obj_x[i], g->map.obj_y[i]);
                if (d < best)
                    best = d;
            }
        if (best < 1000)
            return best;
    }
    for (int t = 0; t < NUM_UNITS; t++)
        if (enemy_of(g, seat, t)) {
            int d = distance(x, y, g->units[t].x, g->units[t].y);
            if (d < best)
                best = d;
        }
    return best;
}

/* 有沒有可以打的敵人（不管這次啟動還能不能打） */
static int can_hit_someone(const GameState *g, int seat, int me)
{
    for (int t = 0; t < NUM_UNITS; t++)
        if (validate_melee(g, seat, me, t) == OK || validate_shoot(g, seat, me, t) == OK)
            return 1;
    return 0;
}

/* 反擊用：附近（走 COUNTER_MOVE 格就能踩到旁邊）有還不是我方的據點 */
static int near_objective_to_take(const GameState *g, int seat, int u)
{
    const Unit *me = &g->units[u];
    for (int i = 0; i < g->map.obj_n; i++)
        if (objective_owner(g, i) != seat &&
            distance(me->x, me->y, g->map.obj_x[i], g->map.obj_y[i]) <= COUNTER_MOVE + 1)
            return 1;
    return 0;
}

static int try_skill(const GameState *g, unsigned *seed, int seat, int me, Cmd *out)
{
    const Unit *u = &g->units[me];
    const UnitStats *s = stats_of(u);
    switch (s->skill) {
    case SK_HEAL:
        for (int t = 0; t < NUM_UNITS; t++)
            if (validate_heal(g, seat, me, t) == OK) {
                *out = with_target(CMD_HEAL, me, t);
                return 1;
            }
        return 0;
    case SK_MARK:
        for (int t = 0; t < NUM_UNITS; t++)
            if (validate_mark(g, seat, me, t) == OK && rand_r(seed) % 2) {
                *out = with_target(CMD_MARK, me, t);
                return 1;
            }
        return 0;
    case SK_AIM:
        if (validate_aim(g, seat, me) == OK)
            for (int t = 0; t < NUM_UNITS; t++)
                if (validate_shoot(g, seat, me, t) == OK) {
                    *out = mk(CMD_AIM, me);
                    return 1;
                }
        return 0;
    case SK_CHARGE: {
        static const int dx[] = {1, -1, 0, 0}, dy[] = {0, 0, 1, -1};
        if (rand_r(seed) % 4 == 0)
            return 0;
        for (int t = 0; t < NUM_UNITS; t++)
            for (int k = 0; k < 4; k++) {
                int x = g->units[t].x + dx[k], y = g->units[t].y + dy[k];
                if (validate_charge(g, seat, me, t, x, y) == OK) {
                    *out = with_target(CMD_CHARGE, me, t);
                    out->x = x;
                    out->y = y;
                    return 1;
                }
            }
        return 0;
    }
    case SK_COMMAND:
    case SK_ENGRAVE: /* 給還沒行動、而且附近有敵人可以打的隊友 */
        for (int t = 0; t < NUM_UNITS; t++) {
            const Unit *a = &g->units[t];
            if (validate_skill(g, seat, me, t) == OK && !a->done && !a->buff_need && !a->buff_dmg &&
                goal_distance(g, seat, a->x, a->y, 0) <= 5) {
                *out = with_target(CMD_SKILL, me, t);
                return 1;
            }
        }
        return 0;
    case SK_WARCRY: {
        int near = 0;
        for (int t = seat * UNITS_PER_SEAT; t < (seat + 1) * UNITS_PER_SEAT; t++)
            if (t != me && unit_alive(&g->units[t]) && !g->units[t].done &&
                distance(g->units[t].x, g->units[t].y, u->x, u->y) <= 2)
                near++;
        if (near >= 2 && validate_skill(g, seat, me, -1) == OK) {
            *out = with_target(CMD_SKILL, me, -1);
            return 1;
        }
        return 0;
    }
    case SK_FRENZY:
        if (g->rage[seat] <= MAX_RAGE - 2 && validate_skill(g, seat, me, -1) == OK) {
            *out = with_target(CMD_SKILL, me, -1);
            return 1;
        }
        return 0;
    case SK_SPREAD:
        if (validate_skill(g, seat, me, -1) == OK) {
            *out = with_target(CMD_SKILL, me, -1);
            return 1;
        }
        return 0;
    case SK_DRAIN:
        for (int t = 0; t < NUM_UNITS; t++)
            if (validate_skill(g, seat, me, t) == OK) {
                *out = with_target(CMD_SKILL, me, t);
                return 1;
            }
        return 0;
    case SK_EXPLODE: { /* 炸到的敵人比自己人多才炸 */
        int foes = 0, friends = 0;
        for (int t = 0; t < NUM_UNITS; t++) {
            const Unit *v = &g->units[t];
            if (t == me || !unit_alive(v) || cheb(v->x, v->y, u->x, u->y) > 1)
                continue;
            if (seat_of_unit(t) == seat)
                friends++;
            else
                foes++;
        }
        if (foes > friends && validate_skill(g, seat, me, -1) == OK) {
            *out = with_target(CMD_SKILL, me, -1);
            return 1;
        }
        return 0;
    }
    default:
        return 0;
    }
}

Cmd bot_pick(const GameState *g, unsigned *seed)
{
    int seat = g->turn_seat;
    if (g->active_unit == -1) {
        int choices[UNITS_PER_SEAT], n = 0;
        for (int u = seat * UNITS_PER_SEAT; u < (seat + 1) * UNITS_PER_SEAT; u++)
            if (validate_activate(g, seat, u) == OK &&
                (!g->counter || can_hit_someone(g, seat, u) || near_objective_to_take(g, seat, u)))
                choices[n++] = u;
        if (g->counter && n == 0)
            return mk(CMD_PASS, -1); /* 沒有人能反擊出效果：放棄 */
        return mk(CMD_ACTIVATE, n ? choices[rand_r(seed) % n] : seat * UNITS_PER_SEAT);
    }

    int me = g->active_unit;
    const Unit *u = &g->units[me];
    Cmd c;
    if (try_skill(g, seed, seat, me, &c))
        return c;

    /* 攻擊：近戰優先，再來射擊；挑血最少的 */
    int best = -1, best_hp = 1000;
    CmdType best_type = CMD_SHOOT;
    for (int t = 0; t < NUM_UNITS; t++) {
        int hp = g->units[t].hp;
        if (validate_melee(g, seat, me, t) == OK && (best_type != CMD_MELEE || hp < best_hp)) {
            best = t;
            best_hp = hp;
            best_type = CMD_MELEE;
        } else if (best_type != CMD_MELEE && validate_shoot(g, seat, me, t) == OK && hp < best_hp) {
            best = t;
            best_hp = hp;
        }
    }
    if (best >= 0)
        return with_target(best_type, me, best);

    /* 移動：沒有射程的往敵人靠，其他的一半機會往據點 */
    int want_obj = g->counter || (stats_of(u)->range > 0 && rand_r(seed) % 2); /* 反擊時去搶據點 */
    int bx = -1, by = -1, bd = goal_distance(g, seat, u->x, u->y, want_obj) * 4;
    for (int y = 0; y < MAP_H; y++)
        for (int x = 0; x < MAP_W; x++)
            if (validate_move(g, seat, me, x, y) == OK) {
                int d = goal_distance(g, seat, x, y, want_obj) * 4 + (int)(rand_r(seed) % 3);
                if (d < bd) {
                    bd = d;
                    bx = x;
                    by = y;
                }
            }
    if (bx >= 0 && rand_r(seed) % 10 != 0) {
        c = mk(CMD_MOVE, me);
        c.x = bx;
        c.y = by;
        return c;
    }
    return mk(CMD_END_ACTIVATION, me);
}

int bot_waiting_for_server(const GameState *g)
{
    if (g->over)
        return 0;
    return game_round_over(g) || seat_wiped_out(g, 0) || seat_wiped_out(g, 1) || g->round > MAX_ROUNDS;
}
