#include "match.h"

#include <stdlib.h>
#include <string.h>

void match_start(Match *m, const Map *map, RollFn roll, void *roll_ctx)
{
    memset(m, 0, sizeof(*m));
    game_init(&m->g, map);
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

/* 每個動作之後：全滅 → 結束；雙方都動完 → 回合結算；打滿回合 → 比分數 */
static void after_action(Match *m, EventList *out)
{
    for (int s = 0; s < NUM_SEATS; s++) {
        if (seat_wiped_out(&m->g, s)) {
            emit_game_over(m, out, 1 - s, OVER_WIPEOUT);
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
        int winner = score[0] > score[1] ? 0 : score[1] > score[0] ? 1 : -1;
        emit_game_over(m, out, winner, OVER_ROUNDS);
    }
}

ErrCode match_command(Match *m, int seat, const Cmd *c, EventList *out)
{
    GameState *g = &m->g;
    ErrCode e;
    Event ev = {0};
    out->n = 0;

    switch (c->type) {
    case CMD_ACTIVATE:
        if ((e = validate_activate(g, seat, c->unit)) != OK)
            return e;
        ev.type = EV_ACTIVATE;
        ev.unit = c->unit;
        emit(m, out, ev);
        return OK; /* 啟動本身不會結束回合 */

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
        ev.type = EV_SHOT;
        ev.unit = c->unit;
        ev.target = c->target;
        ev.need = shot_need(g, c->unit, c->target);
        ev.roll = m->roll(m->roll_ctx);
        ev.hit = ev.roll >= ev.need;
        ev.dmg = ev.hit ? UNIT_STATS[g->units[c->unit].type].dmg : 0;
        break;

    case CMD_END_ACTIVATION:
        if ((e = validate_end(g, seat, c->unit)) != OK)
            return e;
        ev.type = EV_END_ACT;
        ev.unit = c->unit;
        break;

    default:
        return E_BAD_STATE;
    }

    emit(m, out, ev);
    after_action(m, out);
    return OK;
}

void match_forfeit(Match *m, int loser_seat, OverReason reason, EventList *out)
{
    out->n = 0;
    if (m->g.over)
        return;
    emit_game_over(m, out, 1 - loser_seat, reason);
}

int roll_rand_r(void *ctx)
{
    return rand_r((unsigned int *)ctx) % DICE_SIDES + 1;
}
