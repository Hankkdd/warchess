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

static int roll_dice(Match *m, Dice d)
{
    int total = d.bonus;
    for (int i = 0; i < d.n; i++)
        total += m->roll(m->roll_ctx, d.sides);
    return total;
}

/* 擲命中與傷害；優勢擲兩次取高、劣勢擲兩次取低。瞄準過的狙擊手射擊傷害加倍 */
static Event resolve_attack(Match *m, int attacker, int target, AttackKind kind)
{
    const GameState *g = &m->g;
    Event ev = {.type = EV_ATTACK, .unit = attacker, .target = target, .kind = kind};
    ev.need = attack_need(g, attacker, target, kind);
    int mode = attack_mode(g, attacker, target, kind);
    ev.roll = m->roll(m->roll_ctx, DICE_SIDES);
    int eff = ev.roll;
    if (mode != 0) {
        ev.roll2 = m->roll(m->roll_ctx, DICE_SIDES);
        eff = mode > 0 ? (ev.roll > ev.roll2 ? ev.roll : ev.roll2) : (ev.roll < ev.roll2 ? ev.roll : ev.roll2);
    }
    ev.hit = eff >= ev.need;
    if (ev.hit) {
        const UnitStats *st = &UNIT_STATS[g->units[attacker].type];
        ev.dmg = roll_dice(m, kind == ATK_SHOOT ? st->shoot_dmg : st->melee_dmg);
        if (kind == ATK_SHOOT && g->aimed)
            ev.dmg *= 2;
    }
    return ev;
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
        ev = resolve_attack(m, c->unit, c->target, ATK_SHOOT);
        break;

    case CMD_MELEE:
        if ((e = validate_melee(g, seat, c->unit, c->target)) != OK)
            return e;
        ev = resolve_attack(m, c->unit, c->target, ATK_MELEE);
        break;

    case CMD_CHARGE:
        /* 衝鋒 = 移動（移動力 +2）接一次近戰，用一則事件一起送，client 不會看到只做一半的狀態。
         * 近戰的門檻與優勢只看目標有沒有被標記，跟站在哪裡無關，所以先擲再移動也一樣 */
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

void match_timeout(Match *m, EventList *out)
{
    out->n = 0;
    if (m->g.over)
        return;
    int u = timeout_unit(&m->g);
    if (u < 0)
        return;
    Event ev = {.type = EV_TIMEOUT, .unit = u};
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
