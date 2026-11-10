#include "game.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*                         name       hp  range dmg base per_tile */
const UnitStats UNIT_STATS[UNIT_TYPE_COUNT] = {
    [UNIT_ASSAULT] = {"ASSAULT", 10, 3, 3, 6, 2},
    [UNIT_SNIPER]  = {"SNIPER",   6, 6, 4, 6, 1},
};

const char *err_name(ErrCode e)
{
    static const char *names[] = {
        "OK", "PARSE", "BAD_STATE", "NOT_YOUR_TURN", "NO_AP", "OUT_OF_RANGE",
        "BLOCKED", "BAD_TARGET", "ALREADY_DONE", "NO_SUCH_ROOM", "ROOM_FULL",
    };
    if ((unsigned)e >= sizeof(names) / sizeof(names[0]))
        return "UNKNOWN";
    return names[e];
}

const char *over_reason_name(OverReason r)
{
    static const char *names[] = {"wipeout", "rounds", "surrender", "disconnect"};
    if ((unsigned)r >= sizeof(names) / sizeof(names[0]))
        return "unknown";
    return names[r];
}

int map_load(Map *m, int id, const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f)
        return -1;

    memset(m, 0, sizeof(*m));
    m->id = id;

    char line[256];
    int y = 0;
    while (y < MAP_H && fgets(line, sizeof(line), f)) {
        if (line[0] == ';' || line[0] == '\n') /* 註解或空行 */
            continue;
        if (strlen(line) < MAP_W) {
            fclose(f);
            return -1;
        }
        for (int x = 0; x < MAP_W; x++) {
            switch (line[x]) {
            case '.': m->tiles[y][x] = TILE_PLAIN; break;
            case '#': m->tiles[y][x] = TILE_BLOCKED; break;
            default: fclose(f); return -1;
            }
        }
        y++;
    }
    fclose(f);
    return y == MAP_H ? 0 : -1;
}

void game_init(GameState *g, const Map *m)
{
    memset(g, 0, sizeof(*g));
    g->map = *m;
    g->round = 1;
    g->turn_seat = 0;
    g->active_unit = -1;
    g->winner_seat = -1;
    for (int i = 0; i < NUM_UNITS; i++) {
        Unit *u = &g->units[i];
        int slot = i % UNITS_PER_SEAT;
        u->id = i;
        u->owner_seat = seat_of_unit(i);
        u->type = slot < 2 ? UNIT_ASSAULT : UNIT_SNIPER;
        u->x = u->owner_seat == 0 ? 0 : MAP_W - 1;
        u->y = 1 + slot;
        u->hp = UNIT_STATS[u->type].max_hp;
    }
}

/* ---- 查詢 ---- */

int seat_of_unit(int unit_id)
{
    return unit_id / UNITS_PER_SEAT;
}

int unit_alive(const Unit *u)
{
    return u->hp > 0;
}

int distance(int x1, int y1, int x2, int y2)
{
    return abs(x1 - x2) + abs(y1 - y2);
}

int in_bounds(int x, int y)
{
    return x >= 0 && x < MAP_W && y >= 0 && y < MAP_H;
}

static int valid_unit_id(int id)
{
    return id >= 0 && id < NUM_UNITS;
}

int tile_free(const GameState *g, int x, int y)
{
    if (!in_bounds(x, y) || g->map.tiles[y][x] != TILE_PLAIN)
        return 0;
    for (int i = 0; i < NUM_UNITS; i++) {
        const Unit *u = &g->units[i];
        if (unit_alive(u) && u->x == x && u->y == y)
            return 0;
    }
    return 1;
}

int can_activate_any(const GameState *g, int seat)
{
    for (int i = seat * UNITS_PER_SEAT; i < (seat + 1) * UNITS_PER_SEAT; i++)
        if (unit_alive(&g->units[i]) && !g->units[i].done)
            return 1;
    return 0;
}

int game_round_over(const GameState *g)
{
    return g->active_unit == -1 && !can_activate_any(g, 0) && !can_activate_any(g, 1);
}

int seat_wiped_out(const GameState *g, int seat)
{
    for (int i = seat * UNITS_PER_SEAT; i < (seat + 1) * UNITS_PER_SEAT; i++)
        if (unit_alive(&g->units[i]))
            return 0;
    return 1;
}

int shot_need(const GameState *g, int attacker, int target)
{
    const Unit *a = &g->units[attacker];
    const Unit *t = &g->units[target];
    const UnitStats *s = &UNIT_STATS[a->type];
    int need = s->need_base + s->need_per_tile * distance(a->x, a->y, t->x, t->y);
    return need > DICE_SIDES ? DICE_SIDES : need;
}

void round_scores(const GameState *g, int score[NUM_SEATS])
{
    for (int s = 0; s < NUM_SEATS; s++) {
        score[s] = 0;
        int enemy = 1 - s;
        for (int i = enemy * UNITS_PER_SEAT; i < (enemy + 1) * UNITS_PER_SEAT; i++)
            if (!unit_alive(&g->units[i]))
                score[s]++;
    }
}

/* ---- 驗證 ---- */

ErrCode validate_activate(const GameState *g, int seat, int unit)
{
    if (g->over)
        return E_BAD_STATE;
    if (g->turn_seat != seat)
        return E_NOT_YOUR_TURN;
    if (g->active_unit != -1)
        return E_BAD_STATE;
    if (!valid_unit_id(unit) || seat_of_unit(unit) != seat || !unit_alive(&g->units[unit]))
        return E_BAD_TARGET;
    if (g->units[unit].done)
        return E_ALREADY_DONE;
    return OK;
}

/* MOVE / SHOOT 共同的前提：輪到自己、這名隊員正在啟動、還有行動點 */
static ErrCode check_active(const GameState *g, int seat, int unit)
{
    if (g->over)
        return E_BAD_STATE;
    if (g->turn_seat != seat)
        return E_NOT_YOUR_TURN;
    if (g->active_unit == -1 || g->active_unit != unit)
        return E_BAD_STATE;
    if (g->ap < 1)
        return E_NO_AP;
    return OK;
}

ErrCode validate_move(const GameState *g, int seat, int unit, int x, int y)
{
    ErrCode e = check_active(g, seat, unit);
    if (e != OK)
        return e;
    const Unit *u = &g->units[unit];
    if (!in_bounds(x, y) || distance(u->x, u->y, x, y) != 1)
        return E_OUT_OF_RANGE;
    if (!tile_free(g, x, y))
        return E_BLOCKED;
    return OK;
}

ErrCode validate_shoot(const GameState *g, int seat, int unit, int target)
{
    ErrCode e = check_active(g, seat, unit);
    if (e != OK)
        return e;
    if (!valid_unit_id(target) || seat_of_unit(target) == seat ||
        !unit_alive(&g->units[target]))
        return E_BAD_TARGET;
    const Unit *a = &g->units[unit];
    const Unit *t = &g->units[target];
    if (distance(a->x, a->y, t->x, t->y) > UNIT_STATS[a->type].range)
        return E_OUT_OF_RANGE;
    return OK;
}

ErrCode validate_end(const GameState *g, int seat, int unit)
{
    if (g->over)
        return E_BAD_STATE;
    if (g->turn_seat != seat)
        return E_NOT_YOUR_TURN;
    if (g->active_unit == -1 || g->active_unit != unit)
        return E_BAD_STATE;
    return OK;
}

/* ---- 套用事件 ---- */

/* 結束目前的啟動並決定下一個輪到誰：優先換對方，對方沒有可啟動的就同一方繼續 */
static void finish_activation(GameState *g)
{
    g->units[g->active_unit].done = 1;
    g->active_unit = -1;
    g->ap = 0;
    int other = 1 - g->turn_seat;
    if (can_activate_any(g, other))
        g->turn_seat = other;
}

static void spend_ap(GameState *g)
{
    g->ap--;
    if (g->ap <= 0)
        finish_activation(g);
}

void apply_event(GameState *g, const Event *ev)
{
    switch (ev->type) {
    case EV_ACTIVATE:
        g->active_unit = ev->unit;
        g->ap = AP_PER_ACTIVATION;
        break;
    case EV_MOVE:
        g->units[ev->unit].x = ev->x;
        g->units[ev->unit].y = ev->y;
        spend_ap(g);
        break;
    case EV_SHOT:
        if (ev->hit)
            g->units[ev->target].hp -= ev->dmg;
        spend_ap(g);
        break;
    case EV_END_ACT:
        finish_activation(g);
        break;
    case EV_ROUND:
        g->score[0] = ev->score0;
        g->score[1] = ev->score1;
        g->round = ev->round + 1;
        g->turn_seat = 0;
        g->active_unit = -1;
        g->ap = 0;
        for (int i = 0; i < NUM_UNITS; i++)
            g->units[i].done = 0;
        break;
    case EV_GAME_OVER:
        g->over = 1;
        g->winner_seat = ev->winner_seat;
        g->active_unit = -1;
        g->ap = 0;
        break;
    }
    g->last_seq = ev->seq;
}
