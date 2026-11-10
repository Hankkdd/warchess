#include "bot.h"

#include <stdlib.h>

static Cmd mk(CmdType t, int unit)
{
    return (Cmd){.type = t, .unit = unit};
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
    for (int t = 0; t < NUM_UNITS; t++)
        if (validate_shoot(g, seat, me, t) == OK) {
            Cmd c = mk(CMD_SHOOT, me);
            c.target = t;
            return c;
        }

    const Unit *u = &g->units[me];
    int best = -1, best_d = 1000;
    static const int dx[] = {1, -1, 0, 0}, dy[] = {0, 0, 1, -1};
    int start = rand_r(seed) % 4;
    for (int k = 0; k < 4; k++) {
        int i = (start + k) % 4;
        int nx = u->x + dx[i], ny = u->y + dy[i];
        if (validate_move(g, seat, me, nx, ny) != OK)
            continue;
        for (int t = 0; t < NUM_UNITS; t++) {
            if (seat_of_unit(t) == seat || !unit_alive(&g->units[t]))
                continue;
            int d = distance(nx, ny, g->units[t].x, g->units[t].y);
            if (d < best_d) {
                best_d = d;
                best = i;
            }
        }
    }
    if (best >= 0 && rand_r(seed) % 8 != 0) {
        Cmd c = mk(CMD_MOVE, me);
        c.x = u->x + dx[best];
        c.y = u->y + dy[best];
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
