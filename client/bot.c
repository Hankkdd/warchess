#include "bot.h"

#include <stdlib.h>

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

/* 離 (x,y) 最近的「目標」距離：敵人，或還不是我方的據點 */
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
        if (seat_of_unit(t) != seat && unit_alive(&g->units[t])) {
            int d = distance(x, y, g->units[t].x, g->units[t].y);
            if (d < best)
                best = d;
        }
    return best;
}

Cmd bot_pick(const GameState *g, unsigned *seed)
{
    int seat = g->turn_seat;
    if (g->active_unit == -1) {
        int choices[UNITS_PER_SEAT], n = 0;
        for (int u = seat * UNITS_PER_SEAT; u < (seat + 1) * UNITS_PER_SEAT; u++)
            if (validate_activate(g, seat, u) == OK)
                choices[n++] = u;
        return mk(CMD_ACTIVATE, n ? choices[rand_r(seed) % n] : seat * UNITS_PER_SEAT);
    }

    int me = g->active_unit;
    const Unit *u = &g->units[me];

    /* 技能 */
    for (int t = 0; t < NUM_UNITS; t++) {
        if (u->type == UNIT_MEDIC && validate_heal(g, seat, me, t) == OK)
            return with_target(CMD_HEAL, me, t);
        if (u->type == UNIT_SCOUT && validate_mark(g, seat, me, t) == OK && rand_r(seed) % 2)
            return with_target(CMD_MARK, me, t);
    }
    if (u->type == UNIT_SNIPER && validate_aim(g, seat, me) == OK) {
        for (int t = 0; t < NUM_UNITS; t++)
            if (validate_shoot(g, seat, me, t) == OK)
                return mk(CMD_AIM, me);
    }
    if (u->type == UNIT_ASSAULT && g->ap == AP_PER_ACTIVATION && !g->moved && rand_r(seed) % 4) {
        static const int dx[] = {1, -1, 0, 0}, dy[] = {0, 0, 1, -1};
        for (int t = 0; t < NUM_UNITS; t++)
            for (int k = 0; k < 4; k++) {
                int x = g->units[t].x + dx[k], y = g->units[t].y + dy[k];
                if (validate_charge(g, seat, me, t, x, y) == OK) {
                    Cmd c = with_target(CMD_CHARGE, me, t);
                    c.x = x;
                    c.y = y;
                    return c;
                }
            }
    }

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

    /* 移動：往據點或敵人靠近 */
    int want_obj = rand_r(seed) % 2;
    int bx = -1, by = -1, bd = goal_distance(g, seat, u->x, u->y, want_obj);
    for (int y = 0; y < MAP_H; y++)
        for (int x = 0; x < MAP_W; x++)
            if (validate_move(g, seat, me, x, y) == OK) {
                int d = goal_distance(g, seat, x, y, want_obj) * 4 + (int)(rand_r(seed) % 3);
                if (bx < 0 || d < bd * 4) {
                    bd = d / 4;
                    bx = x;
                    by = y;
                }
            }
    if (bx >= 0 && rand_r(seed) % 8 != 0) {
        Cmd c = mk(CMD_MOVE, me);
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
    return game_round_over(g) || seat_wiped_out(g, 0) || seat_wiped_out(g, 1) ||
           g->round > MAX_ROUNDS;
}
