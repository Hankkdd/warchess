#include "game.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*                          name       label   hp mv rng shoot dmg        melee dmg */
const UnitStats UNIT_STATS[UNIT_TYPE_COUNT] = {
    [UNIT_ASSAULT] = {"ASSAULT", "突擊兵", 12, 3, 3, 8, {1, 6, 0}, 6, {2, 6, 0}},
    [UNIT_SNIPER]  = {"SNIPER", "狙擊手", 7, 2, 6, 6, {1, 4, 1}, 12, {1, 3, 0}}, /* 試玩回饋：原本 1d6+2、射程 7 太強 */
    [UNIT_MEDIC]   = {"MEDIC", "醫療兵", 8, 3, 4, 9, {1, 4, 0}, 12, {1, 3, 0}},
    [UNIT_SCOUT]   = {"SCOUT", "偵察兵", 8, 5, 4, 9, {1, 6, 0}, 10, {1, 4, 0}},
};

const Dice HEAL_DICE = {1, 6, 2};

const int TILE_MOVE_COST[TILE_TYPE_COUNT] = {
    [TILE_PLAIN] = 1,
    [TILE_FOREST] = 2,
    [TILE_MOUNTAIN] = 3,
    [TILE_RIVER] = 0,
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

/* ---- 地圖 ---- */

int map_load(Map *m, int id, const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f)
        return -1;

    memset(m, 0, sizeof(*m));
    m->id = id;
    int spawn_n[NUM_SEATS] = {0, 0};
    int sx[NUM_SEATS][UNITS_PER_SEAT], sy[NUM_SEATS][UNITS_PER_SEAT];
    int ok = 1;

    char line[256];
    int y = 0;
    while (ok && y < MAP_H && fgets(line, sizeof(line), f)) {
        if (line[0] == ';' || line[0] == '\n' || line[0] == '\r') /* 註解或空行 */
            continue;
        if (strlen(line) < MAP_W) {
            ok = 0;
            break;
        }
        for (int x = 0; x < MAP_W && ok; x++) {
            Tile t = TILE_PLAIN;
            switch (line[x]) {
            case '.': break;
            case 'f': t = TILE_FOREST; break;
            case 'm': t = TILE_MOUNTAIN; break;
            case '~': t = TILE_RIVER; break;
            case '*':
                if (m->obj_n >= MAX_OBJECTIVES) {
                    ok = 0;
                    break;
                }
                m->obj_x[m->obj_n] = x;
                m->obj_y[m->obj_n] = y;
                m->obj_n++;
                break;
            case '0':
            case '1': {
                int s = line[x] - '0';
                if (spawn_n[s] >= UNITS_PER_SEAT) {
                    ok = 0;
                    break;
                }
                sx[s][spawn_n[s]] = x;
                sy[s][spawn_n[s]] = y;
                spawn_n[s]++;
                break;
            }
            default: ok = 0; break;
            }
            m->tiles[y][x] = t;
        }
        y++;
    }
    fclose(f);
    if (!ok || y != MAP_H || spawn_n[0] != UNITS_PER_SEAT || spawn_n[1] != UNITS_PER_SEAT)
        return -1;

    /* 席位 0 由上往下、席位 1 由下往上，兩邊的兵種位置才會對稱 */
    for (int i = 0; i < UNITS_PER_SEAT; i++) {
        m->spawn_x[0][i] = sx[0][i];
        m->spawn_y[0][i] = sy[0][i];
        m->spawn_x[1][i] = sx[1][UNITS_PER_SEAT - 1 - i];
        m->spawn_y[1][i] = sy[1][UNITS_PER_SEAT - 1 - i];
    }
    return 0;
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
        int seat = seat_of_unit(i), slot = i % UNITS_PER_SEAT;
        u->id = i;
        u->owner_seat = seat;
        u->type = (UnitType)slot; /* 突擊、狙擊、醫療、偵察 */
        u->x = m->spawn_x[seat][slot];
        u->y = m->spawn_y[seat][slot];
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

int unit_at(const GameState *g, int x, int y)
{
    for (int i = 0; i < NUM_UNITS; i++) {
        const Unit *u = &g->units[i];
        if (unit_alive(u) && u->x == x && u->y == y)
            return i;
    }
    return -1;
}

int tile_free(const GameState *g, int x, int y)
{
    return in_bounds(x, y) && TILE_MOVE_COST[g->map.tiles[y][x]] > 0 && unit_at(g, x, y) < 0;
}

int tile_is_cover(const GameState *g, int x, int y)
{
    Tile t = g->map.tiles[y][x];
    return t == TILE_FOREST || t == TILE_MOUNTAIN;
}

/* Dijkstra：地圖只有 77 格，每次都從頭算就好 */
int move_cost(const GameState *g, int unit, int tx, int ty)
{
    if (!valid_unit_id(unit) || !in_bounds(tx, ty))
        return -1;
    const Unit *u = &g->units[unit];
    int dist[MAP_H][MAP_W], done[MAP_H][MAP_W];
    for (int y = 0; y < MAP_H; y++)
        for (int x = 0; x < MAP_W; x++) {
            dist[y][x] = 1 << 20;
            done[y][x] = 0;
        }
    dist[u->y][u->x] = 0;
    static const int dx[] = {1, -1, 0, 0}, dy[] = {0, 0, 1, -1};

    for (;;) {
        int bx = -1, by = -1, best = 1 << 20;
        for (int y = 0; y < MAP_H; y++)
            for (int x = 0; x < MAP_W; x++)
                if (!done[y][x] && dist[y][x] < best) {
                    best = dist[y][x];
                    bx = x;
                    by = y;
                }
        if (bx < 0)
            return -1;
        if (bx == tx && by == ty)
            return best;
        done[by][bx] = 1;
        for (int k = 0; k < 4; k++) {
            int nx = bx + dx[k], ny = by + dy[k];
            if (!tile_free(g, nx, ny))
                continue;
            int nd = best + TILE_MOVE_COST[g->map.tiles[ny][nx]];
            if (nd < dist[ny][nx])
                dist[ny][nx] = nd;
        }
    }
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

int timeout_unit(const GameState *g)
{
    if (g->active_unit != -1)
        return g->active_unit;
    int seat = g->turn_seat;
    for (int i = seat * UNITS_PER_SEAT; i < (seat + 1) * UNITS_PER_SEAT; i++)
        if (unit_alive(&g->units[i]) && !g->units[i].done)
            return i;
    return -1;
}

int objective_owner(const GameState *g, int i)
{
    int count[NUM_SEATS] = {0, 0};
    for (int u = 0; u < NUM_UNITS; u++) {
        const Unit *un = &g->units[u];
        if (unit_alive(un) && distance(un->x, un->y, g->map.obj_x[i], g->map.obj_y[i]) <= 1)
            count[un->owner_seat]++;
    }
    return count[0] > count[1] ? 0 : count[1] > count[0] ? 1 : -1;
}

int attack_need(const GameState *g, int attacker, int target, AttackKind kind)
{
    const Unit *a = &g->units[attacker];
    const Unit *t = &g->units[target];
    const UnitStats *s = &UNIT_STATS[a->type];
    int need = kind == ATK_SHOOT ? s->shoot_need + distance(a->x, a->y, t->x, t->y) / 2 : s->melee_need;
    return need > DICE_SIDES ? DICE_SIDES : need < 2 ? 2 : need;
}

int attack_mode(const GameState *g, int attacker, int target, AttackKind kind)
{
    (void)attacker;
    const Unit *t = &g->units[target];
    int mode = 0;
    if (t->marked)
        mode++; /* 標記：優勢 */
    if (kind == ATK_SHOOT && tile_is_cover(g, t->x, t->y))
        mode--; /* 掩體：劣勢（近戰不受影響） */
    return mode;
}

void round_scores(const GameState *g, int score[NUM_SEATS])
{
    score[0] = g->score[0];
    score[1] = g->score[1];
    for (int i = 0; i < g->map.obj_n; i++) {
        int owner = objective_owner(g, i);
        if (owner >= 0)
            score[owner]++;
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

/* 所有動作共同的前提：輪到自己、這名隊員正在啟動、還有 need_ap 點行動點 */
static ErrCode check_active(const GameState *g, int seat, int unit, int need_ap)
{
    if (g->over)
        return E_BAD_STATE;
    if (g->turn_seat != seat)
        return E_NOT_YOUR_TURN;
    if (g->active_unit == -1 || g->active_unit != unit)
        return E_BAD_STATE;
    if (g->ap < need_ap)
        return E_NO_AP;
    return OK;
}

static int is_enemy(const GameState *g, int seat, int target)
{
    return valid_unit_id(target) && seat_of_unit(target) != seat && unit_alive(&g->units[target]);
}

static int is_ally(const GameState *g, int seat, int target)
{
    return valid_unit_id(target) && seat_of_unit(target) == seat && unit_alive(&g->units[target]);
}

static int unit_dist(const GameState *g, int a, int b)
{
    return distance(g->units[a].x, g->units[a].y, g->units[b].x, g->units[b].y);
}

/* 走到 (x,y)，最多花 budget；回傳錯誤代碼 */
static ErrCode check_path(const GameState *g, int unit, int x, int y, int budget)
{
    if (!in_bounds(x, y))
        return E_OUT_OF_RANGE;
    if (!tile_free(g, x, y))
        return E_BLOCKED;
    int c = move_cost(g, unit, x, y);
    if (c < 0 || c > budget)
        return E_OUT_OF_RANGE;
    return OK;
}

ErrCode validate_move(const GameState *g, int seat, int unit, int x, int y)
{
    ErrCode e = check_active(g, seat, unit, 1);
    if (e != OK)
        return e;
    if (g->aimed)
        return E_BAD_STATE; /* 瞄準之後不能移動 */
    return check_path(g, unit, x, y, UNIT_STATS[g->units[unit].type].move);
}

ErrCode validate_shoot(const GameState *g, int seat, int unit, int target)
{
    ErrCode e = check_active(g, seat, unit, 1);
    if (e != OK)
        return e;
    if (!is_enemy(g, seat, target))
        return E_BAD_TARGET;
    if (unit_dist(g, unit, target) > UNIT_STATS[g->units[unit].type].range)
        return E_OUT_OF_RANGE;
    return OK;
}

ErrCode validate_melee(const GameState *g, int seat, int unit, int target)
{
    ErrCode e = check_active(g, seat, unit, 1);
    if (e != OK)
        return e;
    if (!is_enemy(g, seat, target))
        return E_BAD_TARGET;
    if (unit_dist(g, unit, target) != 1)
        return E_OUT_OF_RANGE;
    return OK;
}

ErrCode validate_charge(const GameState *g, int seat, int unit, int target, int x, int y)
{
    ErrCode e = check_active(g, seat, unit, AP_PER_ACTIVATION);
    if (e != OK)
        return e;
    if (g->units[unit].type != UNIT_ASSAULT || g->moved)
        return E_BAD_STATE;
    if (!is_enemy(g, seat, target))
        return E_BAD_TARGET;
    const Unit *t = &g->units[target];
    if (distance(x, y, t->x, t->y) != 1)
        return E_OUT_OF_RANGE;
    const Unit *u = &g->units[unit];
    if (u->x == x && u->y == y)
        return OK; /* 已經貼著目標：原地衝鋒 */
    return check_path(g, unit, x, y, UNIT_STATS[UNIT_ASSAULT].move + CHARGE_EXTRA_MOVE);
}

ErrCode validate_aim(const GameState *g, int seat, int unit)
{
    ErrCode e = check_active(g, seat, unit, AP_PER_ACTIVATION); /* 瞄準完還要能射 */
    if (e != OK)
        return e;
    if (g->units[unit].type != UNIT_SNIPER || g->moved || g->aimed)
        return E_BAD_STATE;
    return OK;
}

ErrCode validate_heal(const GameState *g, int seat, int unit, int target)
{
    ErrCode e = check_active(g, seat, unit, 1);
    if (e != OK)
        return e;
    if (g->units[unit].type != UNIT_MEDIC)
        return E_BAD_STATE;
    if (!is_ally(g, seat, target) || target == unit)
        return E_BAD_TARGET;
    if (unit_dist(g, unit, target) != 1)
        return E_OUT_OF_RANGE;
    if (g->units[target].hp >= UNIT_STATS[g->units[target].type].max_hp)
        return E_BAD_TARGET; /* 滿血 */
    return OK;
}

ErrCode validate_mark(const GameState *g, int seat, int unit, int target)
{
    ErrCode e = check_active(g, seat, unit, 1);
    if (e != OK)
        return e;
    if (g->units[unit].type != UNIT_SCOUT)
        return E_BAD_STATE;
    if (!is_enemy(g, seat, target) || g->units[target].marked)
        return E_BAD_TARGET;
    if (unit_dist(g, unit, target) > UNIT_STATS[UNIT_SCOUT].range)
        return E_OUT_OF_RANGE;
    return OK;
}

ErrCode validate_end(const GameState *g, int seat, int unit)
{
    return check_active(g, seat, unit, 0);
}

/* ---- 套用事件 ---- */

/* 結束目前的啟動並決定下一個輪到誰：優先換對方，對方沒有可啟動的就同一方繼續 */
static void finish_activation(GameState *g)
{
    g->units[g->active_unit].done = 1;
    g->active_unit = -1;
    g->ap = 0;
    g->moved = 0;
    g->aimed = 0;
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
        g->moved = 0;
        g->aimed = 0;
        break;
    case EV_MOVE:
        g->units[ev->unit].x = ev->x;
        g->units[ev->unit].y = ev->y;
        g->moved = 1;
        spend_ap(g);
        break;
    case EV_ATTACK:
        if (ev->hit)
            g->units[ev->target].hp -= ev->dmg;
        if (ev->kind == ATK_SHOOT)
            g->aimed = 0; /* 瞄準只加倍下一發 */
        spend_ap(g);
        break;
    case EV_CHARGE:
        g->units[ev->unit].x = ev->x;
        g->units[ev->unit].y = ev->y;
        g->moved = 1;
        if (ev->hit)
            g->units[ev->target].hp -= ev->dmg;
        g->ap = 1; /* 衝鋒用掉整次啟動 */
        spend_ap(g);
        break;
    case EV_HEAL: {
        Unit *t = &g->units[ev->target];
        int max = UNIT_STATS[t->type].max_hp;
        t->hp = t->hp + ev->amount > max ? max : t->hp + ev->amount;
        spend_ap(g);
        break;
    }
    case EV_AIM:
        g->aimed = 1;
        spend_ap(g);
        break;
    case EV_MARK:
        g->units[ev->target].marked = 1;
        spend_ap(g);
        break;
    case EV_END_ACT:
        finish_activation(g);
        break;
    case EV_TIMEOUT:
        g->active_unit = ev->unit; /* 還沒選人時，等於這名隊員啟動後馬上結束 */
        finish_activation(g);
        break;
    case EV_ROUND:
        g->score[0] = ev->score0;
        g->score[1] = ev->score1;
        g->round = ev->round + 1;
        g->turn_seat = 0;
        g->active_unit = -1;
        g->ap = 0;
        g->moved = 0;
        g->aimed = 0;
        for (int i = 0; i < NUM_UNITS; i++) {
            g->units[i].done = 0;
            g->units[i].marked = 0; /* 標記到回合結束 */
        }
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
