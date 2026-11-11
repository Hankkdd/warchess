#include "game.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- 數值表（調平衡改這裡；設計說明見 docs/factions.md） ---- */

#define D(n, s, b) {n, s, b}
#define NO_DICE {0, 0, 0}

/*  name           label       faction        hp mv rng shoot  sdmg          melee mdmg          skill        passive  ctrl */
const UnitStats UNIT_STATS[UNIT_TYPE_COUNT] = {
    [U_SWORDSMAN]    = {"SWORDSMAN", "劍士", FAC_KINGDOM, 29, 3, 3, 7, D(1, 6, 0), 5, D(2, 6, 2), SK_CHARGE, 0, 2},
    [U_LONGBOW]      = {"LONGBOW", "長弓手", FAC_KINGDOM, 11, 2, 6, 5, D(1, 6, 2), 10, D(1, 4, 0), SK_AIM, 0, 2},
    [U_PRIEST]       = {"PRIEST", "牧師", FAC_KINGDOM, 13, 3, 4, 8, D(1, 6, 0), 10, D(1, 4, 1), SK_HEAL, 0, 2},
    [U_RANGER]       = {"RANGER", "遊俠", FAC_KINGDOM, 13, 4, 4, 8, D(1, 6, 1), 8, D(1, 6, 0), SK_MARK, 0, 2},

    [U_DW_CAPTAIN]   = {"DW_CAPTAIN", "鐵衛隊長", FAC_DWARF, 30, 3, 3, 8, D(1, 6, 0), 6, D(1, 6, 2), SK_COMMAND, 0, 2},
    [U_DW_SHIELD]    = {"DW_SHIELD", "盾衛", FAC_DWARF, 24, 2, 0, 0, NO_DICE, 7, D(1, 6, 0), SK_NONE, PA_SHIELDWALL, 2},
    [U_DW_GUNNER]    = {"DW_GUNNER", "火銃手", FAC_DWARF, 14, 3, 5, 7, D(1, 6, 0), 11, D(1, 3, 0), SK_NONE, PA_VOLLEY, 2},
    [U_DW_RUNESMITH] = {"DW_RUNESMITH", "弩手", FAC_DWARF, 14, 3, 4, 8, D(1, 6, 0), 9, D(1, 4, 0), SK_NONE, 0, 2},
    [U_DW_BERSERKER] = {"DW_BERSERKER", "斧狂戰士", FAC_DWARF, 18, 4, 0, 0, NO_DICE, 6, D(1, 6, 1), SK_NONE, PA_CLEAVE, 2},

    [U_GS_WARBOSS]   = {"GS_WARBOSS", "戰酋", FAC_GREENSKIN, 27, 4, 3, 9, D(1, 4, 0), 6, D(1, 6, 3), SK_WARCRY, 0, 2},
    [U_GS_GOBLIN]    = {"GS_GOBLIN", "自爆哥布林", FAC_GREENSKIN, 5, 4, 0, 0, NO_DICE, 0, NO_DICE, SK_EXPLODE, 0, 0},
    [U_GS_AXE]       = {"GS_AXE", "獸人斧手", FAC_GREENSKIN, 11, 3, 0, 0, NO_DICE, 7, D(1, 6, 1), SK_NONE, 0, 1},
    [U_GS_SPEAR]     = {"GS_SPEAR", "投矛手", FAC_GREENSKIN, 11, 3, 4, 8, D(1, 6, 0), 10, D(1, 4, 0), SK_NONE, PA_PIERCE, 1},
    [U_GS_TROLL]     = {"GS_TROLL", "洞穴巨魔", FAC_GREENSKIN, 22, 3, 0, 0, NO_DICE, 7, D(2, 4, 1), SK_NONE, PA_REGEN, 1},
    [U_GS_SHAMAN]    = {"GS_SHAMAN", "薩滿", FAC_GREENSKIN, 10, 3, 4, 9, D(1, 4, 0), 12, D(1, 3, 0), SK_FRENZY, 0, 1},

    [U_PL_PRIEST]    = {"PL_PRIEST", "疫病祭司", FAC_PLAGUE, 27, 3, 3, 9, D(1, 4, 0), 10, D(1, 4, 0), SK_SPREAD, 0, 2},
    [U_PL_HULK]      = {"PL_HULK", "腐屍巨漢", FAC_PLAGUE, 30, 2, 0, 0, NO_DICE, 7, D(2, 4, 0), SK_NONE, PA_PUSSKIN, 2},
    [U_PL_BANNER]    = {"PL_BANNER", "瘟疫旗手", FAC_PLAGUE, 16, 3, 0, 0, NO_DICE, 9, D(1, 4, 0), SK_NONE, PA_STENCH, 2},
    [U_PL_ARCHER]    = {"PL_ARCHER", "毒箭手", FAC_PLAGUE, 13, 3, 6, 7, D(1, 4, 0), 12, D(1, 3, 0), SK_NONE, 0, 1},
    [U_PL_LEECH]     = {"PL_LEECH", "屍蛆術士", FAC_PLAGUE, 13, 3, 3, 9, D(1, 4, 0), 11, D(1, 3, 0), SK_DRAIN, 0, 1},
    [U_PL_ASSASSIN]  = {"PL_ASSASSIN", "骨刃刺客", FAC_PLAGUE, 13, 4, 0, 0, NO_DICE, 6, D(1, 6, 1), SK_NONE, PA_EXECUTE, 1},
};

/* 擊殺分：每個陣營全滅時對方拿到的總分都是 8，人少的陣營每名比較值錢。
 * 自爆哥布林是 0（它本來就是拿來犧牲的） */
const int KILL_VALUE[UNIT_TYPE_COUNT] = {
    [U_SWORDSMAN] = 2,  [U_LONGBOW] = 2,     [U_PRIEST] = 2,       [U_RANGER] = 2,
    [U_DW_CAPTAIN] = 2, [U_DW_SHIELD] = 2,   [U_DW_GUNNER] = 2,    [U_DW_RUNESMITH] = 1, [U_DW_BERSERKER] = 1,
    [U_GS_WARBOSS] = 2, [U_GS_GOBLIN] = 0,   [U_GS_AXE] = 1,       [U_GS_SPEAR] = 1,     [U_GS_TROLL] = 2,
    [U_GS_SHAMAN] = 1,  [U_PL_PRIEST] = 2,   [U_PL_HULK] = 2,      [U_PL_BANNER] = 1,    [U_PL_ARCHER] = 1,
    [U_PL_LEECH] = 1,   [U_PL_ASSASSIN] = 1,
};

const char *const UNIT_DESC[UNIT_TYPE_COUNT] = {
    [U_SWORDSMAN] = "衝鋒（技能，2 點）：移動力 +2 走到敵人旁邊，接一次近戰",
    [U_LONGBOW] = "瞄準（技能，1 點）：這次啟動還沒移動才能用；之後不能移動，下一發射擊命運骰 +2",
    [U_PRIEST] = "治療（技能，1 點）：3 格內的一名隊友回 1d6+2 血，並解除感染",
    [U_RANGER] = "標記（技能，1 點）：射程內一名敵人到回合結束前，全隊攻擊它都取得優勢",
    [U_DW_CAPTAIN] = "號令（技能，1 點）：相鄰隊友本回合下次攻擊命中門檻 −2、傷害 +2",
    [U_DW_SHIELD] = "盾牆（被動）：相鄰的隊友被射擊時，射擊方劣勢",
    [U_DW_GUNNER] = "齊射（被動）：同一次啟動的第二發射擊，命中門檻 −2",
    [U_DW_RUNESMITH] = "沒有技能；射程中等的穩定火力",
    [U_DW_BERSERKER] = "狂斧（被動）：近戰命中時，目標旁邊的另一名敵人也受 1 點傷害",
    [U_GS_WARBOSS] = "戰嚎（技能，1 點，每回合一次）：2 格內的隊友本回合移動 +1",
    [U_GS_GOBLIN] = "引爆（技能，1 點）：周圍 1 格（含斜角）所有單位受 1d6+2 傷害，連自己人也會炸到；自己陣亡。控制值 0",
    [U_GS_AXE] = "沒有技能；吃綠皮的衝鋒加成（先移動再近戰，傷害 +2）",
    [U_GS_SPEAR] = "穿刺（被動）：射擊無視掩體",
    [U_GS_TROLL] = "再生（被動）：每次啟動開始時回 2 血",
    [U_GS_SHAMAN] = "狂熱（技能，1 點，每回合一次）：2 格內的隊友（含自己）本回合下次攻擊傷害 +2",
    [U_PL_PRIEST] = "散播（技能，1 點，每回合一次）：2 格內所有敵人感染",
    [U_PL_HULK] = "膿皮（被動）：近戰攻擊它的敵人會被感染",
    [U_PL_BANNER] = "腐臭（被動）：2 格內的敵人命中門檻 +2",
    [U_PL_ARCHER] = "沒有技能；射程長，打中就讓目標感染",
    [U_PL_LEECH] = "汲取（技能，1 點）：射程內一名感染的敵人受 1d4+1 傷害，自己或相鄰隊友裡缺血最多的回等量的血",
    [U_PL_ASSASSIN] = "處決（被動）：攻擊感染的目標，傷害 +2",
};

const char *const FACTION_DESC[FACTION_COUNT] = {
    [FAC_KINGDOM] = "王國遊騎隊：4 名精英，每人一個專屬技能；聖甲（受到的攻擊傷害 −1，最少 1）",
    [FAC_DWARF] = "矮人鐵衛：連擊（一次啟動可以射擊兩次或近戰兩次）",
    [FAC_GREENSKIN] = "綠皮戰幫：怒氣（每次啟動的第一次攻擊擲出大失誤，自動重擲一次）、衝鋒（先移動再近戰，傷害 +2）",
    [FAC_PLAGUE] = "腐沼教團：感染（打中就感染：受到的攻擊傷害 +2，治療才會解除）、腐皮（單次 3 點以上的傷害減 1）",
};

const FactionInfo FACTIONS[FACTION_COUNT] = {
    [FAC_KINGDOM] = {"KINGDOM", "王國遊騎隊", 4, {U_SWORDSMAN, U_LONGBOW, U_PRIEST, U_RANGER}},
    [FAC_DWARF] = {"DWARF", "矮人鐵衛", 5, {U_DW_SHIELD, U_DW_CAPTAIN, U_DW_GUNNER, U_DW_RUNESMITH, U_DW_BERSERKER}},
    [FAC_GREENSKIN] = {"GREENSKIN", "綠皮戰幫", 8,
                       {U_GS_WARBOSS, U_GS_AXE, U_GS_AXE, U_GS_TROLL, U_GS_GOBLIN, U_GS_GOBLIN, U_GS_SPEAR, U_GS_SHAMAN}},
    [FAC_PLAGUE] = {"PLAGUE", "腐沼教團", 6, {U_PL_HULK, U_PL_PRIEST, U_PL_BANNER, U_PL_ASSASSIN, U_PL_ARCHER, U_PL_LEECH}},
};

const Dice HEAL_DICE = {1, 6, 2};
const Dice EXPLODE_DICE = {1, 6, 2};
const Dice DRAIN_DICE = {1, 4, 1};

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
    static const char *names[] = {"wipeout", "rounds", "surrender", "disconnect", "commander"};
    if ((unsigned)r >= sizeof(names) / sizeof(names[0]))
        return "unknown";
    return names[r];
}

static const char *MODE_NAMES[MODE_COUNT] = {"DECAP", "WIPE"};
static const char *MODE_LABELS[MODE_COUNT] = {"斬首", "殲滅"};

const char *mode_name(GameMode m)
{
    return (unsigned)m < MODE_COUNT ? MODE_NAMES[m] : "DECAP";
}

const char *mode_label(GameMode m)
{
    return (unsigned)m < MODE_COUNT ? MODE_LABELS[m] : "斬首";
}

int mode_from_name(const char *name)
{
    for (int m = 0; m < MODE_COUNT; m++)
        if (strcmp(name, MODE_NAMES[m]) == 0)
            return m;
    return -1;
}

int faction_from_name(const char *name)
{
    for (int f = 0; f < FACTION_COUNT; f++)
        if (strcmp(name, FACTIONS[f].name) == 0)
            return f;
    return -1;
}

const char *unit_glyph(UnitType t)
{
    static char glyph[UNIT_TYPE_COUNT][8];
    if ((unsigned)t >= UNIT_TYPE_COUNT)
        return "?";
    if (!glyph[t][0]) { /* 取 UTF-8 的第一個字 */
        const unsigned char *p = (const unsigned char *)UNIT_STATS[t].label;
        int len = p[0] < 0x80 ? 1 : p[0] < 0xE0 ? 2 : p[0] < 0xF0 ? 3 : 4;
        memcpy(glyph[t], p, (size_t)len);
        glyph[t][len] = '\0';
    }
    return glyph[t];
}

const char *skill_name(Skill s)
{
    static const char *names[] = {
        [SK_NONE] = NULL,      [SK_CHARGE] = "衝鋒", [SK_AIM] = "瞄準",    [SK_HEAL] = "治療",
        [SK_MARK] = "標記",    [SK_COMMAND] = "號令", [SK_WARCRY] = "戰嚎",
        [SK_EXPLODE] = "引爆", [SK_FRENZY] = "狂熱", [SK_SPREAD] = "散播",  [SK_DRAIN] = "汲取",
    };
    return (unsigned)s < sizeof(names) / sizeof(names[0]) ? names[s] : NULL;
}

/* ---- 地圖 ---- */

int map_load(Map *m, int id, const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f)
        return -1;

    memset(m, 0, sizeof(*m));
    m->id = id;
    int n0 = 0, ok = 1;
    int sx[UNITS_PER_SEAT], sy[UNITS_PER_SEAT];
    char mark[MAP_H][MAP_W];
    memset(mark, 0, sizeof(mark));

    char line[512];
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
            mark[y][x] = line[x];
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
                if (n0 >= UNITS_PER_SEAT) {
                    ok = 0;
                    break;
                }
                sx[n0] = x;
                sy[n0] = y;
                n0++;
                break;
            case '1': break;
            default: ok = 0; break;
            }
            m->tiles[y][x] = t;
        }
        y++;
    }
    fclose(f);
    if (!ok || y != MAP_H || n0 != UNITS_PER_SEAT)
        return -1;

    /* 靠中線（y 接近中間）的出生點排前面，人少的陣營才會站在中間 */
    for (int i = 0; i < n0; i++)
        for (int j = i + 1; j < n0; j++) {
            int di = abs(2 * sy[i] - (MAP_H - 1)), dj = abs(2 * sy[j] - (MAP_H - 1));
            if (dj < di || (dj == di && (sy[j] < sy[i] || (sy[j] == sy[i] && sx[j] > sx[i])))) {
                int t = sx[i]; sx[i] = sx[j]; sx[j] = t;
                t = sy[i]; sy[i] = sy[j]; sy[j] = t;
            }
        }
    for (int i = 0; i < UNITS_PER_SEAT; i++) {
        m->spawn_x[0][i] = sx[i];
        m->spawn_y[0][i] = sy[i];
        m->spawn_x[1][i] = MAP_W - 1 - sx[i]; /* 對稱點 */
        m->spawn_y[1][i] = MAP_H - 1 - sy[i];
        if (mark[m->spawn_y[1][i]][m->spawn_x[1][i]] != '1')
            return -1; /* 地圖不對稱 */
    }
    return 0;
}

static void start_turn(GameState *g, int seat); /* 下面定義 */

void game_init(GameState *g, const Map *m, Faction f0, Faction f1)
{
    memset(g, 0, sizeof(*g));
    g->map = *m;
    g->faction[0] = f0;
    g->faction[1] = f1;
    g->round = 1;
    g->turn_seat = 0;
    g->active_unit = -1;
    g->winner_seat = -1;
    for (int seat = 0; seat < NUM_SEATS; seat++) {
        const FactionInfo *fi = &FACTIONS[g->faction[seat]];
        for (int slot = 0; slot < UNITS_PER_SEAT; slot++) {
            Unit *u = &g->units[seat * UNITS_PER_SEAT + slot];
            u->id = seat * UNITS_PER_SEAT + slot;
            u->owner_seat = seat;
            if (slot >= fi->count)
                continue; /* 空位 */
            u->present = 1;
            u->type = fi->roster[slot];
            u->x = m->spawn_x[seat][slot];
            u->y = m->spawn_y[seat][slot];
            u->hp = UNIT_STATS[u->type].max_hp;
        }
    }
    start_turn(g, 0); /* 第一輪的連動名額 */
}

/* ---- 查詢 ---- */

int seat_of_unit(int unit_id)
{
    return unit_id / UNITS_PER_SEAT;
}

int unit_alive(const Unit *u)
{
    return u->present && u->hp > 0;
}

const UnitStats *stats_of(const Unit *u)
{
    return &UNIT_STATS[u->type];
}

int distance(int x1, int y1, int x2, int y2)
{
    return abs(x1 - x2) + abs(y1 - y2);
}

static int chebyshev(int x1, int y1, int x2, int y2)
{
    int dx = abs(x1 - x2), dy = abs(y1 - y2);
    return dx > dy ? dx : dy;
}

int in_bounds(int x, int y)
{
    return x >= 0 && x < MAP_W && y >= 0 && y < MAP_H;
}

static int valid_unit_id(int id)
{
    return id >= 0 && id < NUM_UNITS;
}

static Faction faction_of(const GameState *g, int unit)
{
    return g->faction[seat_of_unit(unit)];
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

int move_budget(const GameState *g, int unit)
{
    const Unit *u = &g->units[unit];
    int mv = stats_of(u)->move + u->move_bonus;
    if (g->counter && mv > COUNTER_MOVE)
        mv = COUNTER_MOVE; /* 反擊時移動有上限 */
    return mv < 0 ? 0 : mv;
}

/* Dijkstra：地圖只有 117 格，每次都從頭算就好 */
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

int attack_limit(const GameState *g, int unit)
{
    return faction_of(g, unit) == FAC_DWARF ? 2 : 1; /* 連擊 */
}

int can_activate_any(const GameState *g, int seat)
{
    for (int i = seat * UNITS_PER_SEAT; i < (seat + 1) * UNITS_PER_SEAT; i++)
        if (unit_alive(&g->units[i]) && !g->units[i].done)
            return 1;
    return 0;
}

int can_counter_any(const GameState *g, int seat)
{
    for (int i = seat * UNITS_PER_SEAT; i < (seat + 1) * UNITS_PER_SEAT; i++)
        if (unit_alive(&g->units[i]) && g->units[i].done && !g->units[i].countered)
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
    if (g->counter)
        return -1;
    int seat = g->turn_seat;
    for (int i = seat * UNITS_PER_SEAT; i < (seat + 1) * UNITS_PER_SEAT; i++)
        if (unit_alive(&g->units[i]) && !g->units[i].done)
            return i;
    return -1;
}

int objective_in_zone(const GameState *g, int i, int x, int y)
{
    return distance(x, y, g->map.obj_x[i], g->map.obj_y[i]) <= OBJ_RANGE;
}

void objective_control(const GameState *g, int i, int ctrl[NUM_SEATS])
{
    ctrl[0] = ctrl[1] = 0;
    for (int u = 0; u < NUM_UNITS; u++) {
        const Unit *un = &g->units[u];
        if (unit_alive(un) && objective_in_zone(g, i, un->x, un->y))
            ctrl[un->owner_seat] += stats_of(un)->ctrl;
    }
}

int objective_owner(const GameState *g, int i)
{
    int c[NUM_SEATS];
    objective_control(g, i, c);
    return c[0] > c[1] ? 0 : c[1] > c[0] ? 1 : -1;
}

/* 有沒有 passive 能力的友軍（seat 一方、不含 except）在 (x,y) 的 range 以內 */
static int ally_with_passive_near(const GameState *g, int seat, int passive, int x, int y, int range, int except)
{
    for (int i = seat * UNITS_PER_SEAT; i < (seat + 1) * UNITS_PER_SEAT; i++) {
        const Unit *u = &g->units[i];
        if (i != except && unit_alive(u) && (stats_of(u)->passive & passive) && distance(u->x, u->y, x, y) <= range)
            return 1;
    }
    return 0;
}

int fate_bonus(const GameState *g, int attacker, int target, AttackKind kind)
{
    const Unit *a = &g->units[attacker];
    const Unit *t = &g->units[target];
    const UnitStats *s = stats_of(a);
    /* 兵種原本的命中門檻換算成擅不擅長：6 以下 +1、11 以上 −1 */
    int need = kind == ATK_SHOOT ? s->shoot_need : s->melee_need;
    int b = need <= 6 ? 1 : need >= 11 ? -1 : 0;
    if (kind == ATK_SHOOT && distance(a->x, a->y, t->x, t->y) >= 4)
        b -= 1; /* 遠距離 */
    if (ally_with_passive_near(g, t->owner_seat, PA_STENCH, a->x, a->y, 2, -1))
        b -= 1; /* 腐臭 */
    if (a->buff_need < 0)
        b += 1; /* 號令 */
    if (kind == ATK_SHOOT && g->aimed && g->active_unit == attacker)
        b += 2; /* 瞄準 */
    if (kind == ATK_SHOOT && (s->passive & PA_VOLLEY) && g->active_unit == attacker && g->shots >= 1)
        b += 1; /* 齊射 */
    return b > 2 ? 2 : b < -2 ? -2 : b;
}

int fate_damage(int fate, int rolled)
{
    if (fate <= 1)
        return 0;
    if (fate >= 6)
        return rolled + (rolled + 1) / 2; /* 爆擊 ×1.5 */
    if (fate >= 4)
        return rolled + (rolled + 3) / 4; /* 重擊 ×1.25 */
    return rolled;
}

const char *fate_name(int fate)
{
    return fate <= 1 ? "大失誤" : fate >= 6 ? "爆擊" : fate >= 4 ? "重擊" : "普通";
}

int is_commander(UnitType t)
{
    return t == U_SWORDSMAN || t == U_DW_CAPTAIN || t == U_GS_WARBOSS || t == U_PL_PRIEST;
}

int commander_of(const GameState *g, int seat)
{
    for (int i = seat * UNITS_PER_SEAT; i < (seat + 1) * UNITS_PER_SEAT; i++)
        if (g->units[i].present && is_commander(g->units[i].type))
            return i;
    return -1;
}

int attack_mode(const GameState *g, int attacker, int target, AttackKind kind)
{
    const Unit *a = &g->units[attacker];
    const Unit *t = &g->units[target];
    int mode = 0;
    if (t->marked)
        mode++; /* 標記：優勢 */
    if (kind == ATK_SHOOT) {
        int cover = tile_is_cover(g, t->x, t->y) && !(stats_of(a)->passive & PA_PIERCE);
        int shield = ally_with_passive_near(g, t->owner_seat, PA_SHIELDWALL, t->x, t->y, 1, target);
        if (cover || shield)
            mode--; /* 掩體或盾牆：劣勢（兩個都有也只算一次） */
    }
    return mode > 1 ? 1 : mode < -1 ? -1 : mode;
}

int final_damage(const GameState *g, int attacker, int target, AttackKind kind, int rolled)
{
    const Unit *a = &g->units[attacker];
    const Unit *t = &g->units[target];
    int d = rolled;
    if (kind == ATK_MELEE && faction_of(g, attacker) == FAC_GREENSKIN && g->moved && g->active_unit == attacker)
        d += 2; /* 綠皮衝鋒 */
    if ((stats_of(a)->passive & PA_EXECUTE) && t->infected)
        d += 2; /* 處決 */
    d += a->buff_dmg; /* 號令、狂熱 */
    if (t->infected)
        d += 2; /* 感染：受到的攻擊傷害 +2 */
    if (faction_of(g, target) == FAC_PLAGUE && d >= 3)
        d -= 1; /* 腐皮 */
    if (faction_of(g, target) == FAC_KINGDOM && d > 1)
        d -= 1; /* 聖甲：受到的攻擊傷害 −1，最少 1 */
    return d;
}

int cleave_target(const GameState *g, int attacker, int target)
{
    if (!(stats_of(&g->units[attacker])->passive & PA_CLEAVE))
        return -1;
    const Unit *t = &g->units[target];
    int seat = t->owner_seat;
    for (int i = seat * UNITS_PER_SEAT; i < (seat + 1) * UNITS_PER_SEAT; i++) {
        const Unit *u = &g->units[i];
        if (i != target && unit_alive(u) && distance(u->x, u->y, t->x, t->y) == 1)
            return i;
    }
    return -1;
}

int drain_heal_target(const GameState *g, int unit)
{
    const Unit *me = &g->units[unit];
    int best = unit, best_missing = stats_of(me)->max_hp - me->hp;
    int seat = me->owner_seat;
    for (int i = seat * UNITS_PER_SEAT; i < (seat + 1) * UNITS_PER_SEAT; i++) {
        const Unit *u = &g->units[i];
        if (i == unit || !unit_alive(u) || distance(u->x, u->y, me->x, me->y) != 1)
            continue;
        int missing = stats_of(u)->max_hp - u->hp;
        if (missing > best_missing) {
            best = i;
            best_missing = missing;
        }
    }
    return best;
}

void round_scores(const GameState *g, int score[NUM_SEATS])
{
    /* 第二版規則沒有據點分，分數只有擊殺分（kill_points 另外算） */
    score[0] = g->score[0];
    score[1] = g->score[1];
}

int kill_points(const GameState *g, int seat)
{
    int pts = 0;
    for (int i = 0; i < NUM_UNITS; i++) {
        const Unit *u = &g->units[i];
        if (u->present && u->hp <= 0 && seat_of_unit(i) != seat)
            pts += KILL_VALUE[u->type];
    }
    return pts;
}

int total_score(const GameState *g, int seat)
{
    return g->score[seat] + kill_points(g, seat);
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
    const Unit *u = &g->units[unit];
    if (g->counter)
        return u->done && !u->countered ? OK : E_ALREADY_DONE; /* 反擊：選已行動、這回合還沒反擊過的 */
    if (u->done)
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
    return check_path(g, unit, x, y, move_budget(g, unit));
}

ErrCode validate_shoot(const GameState *g, int seat, int unit, int target)
{
    ErrCode e = check_active(g, seat, unit, 1);
    if (e != OK)
        return e;
    const UnitStats *s = stats_of(&g->units[unit]);
    if (s->range <= 0 || g->shots >= attack_limit(g, unit))
        return E_BAD_STATE;
    if (!is_enemy(g, seat, target))
        return E_BAD_TARGET;
    if (unit_dist(g, unit, target) > s->range)
        return E_OUT_OF_RANGE;
    return OK;
}

ErrCode validate_melee(const GameState *g, int seat, int unit, int target)
{
    ErrCode e = check_active(g, seat, unit, 1);
    if (e != OK)
        return e;
    if (stats_of(&g->units[unit])->melee_need <= 0 || g->melees >= attack_limit(g, unit))
        return E_BAD_STATE;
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
    if (stats_of(&g->units[unit])->skill != SK_CHARGE || g->moved || g->melees >= attack_limit(g, unit))
        return E_BAD_STATE;
    if (!is_enemy(g, seat, target))
        return E_BAD_TARGET;
    const Unit *t = &g->units[target];
    if (distance(x, y, t->x, t->y) != 1)
        return E_OUT_OF_RANGE;
    const Unit *u = &g->units[unit];
    if (u->x == x && u->y == y)
        return OK; /* 已經貼著目標：原地衝鋒 */
    return check_path(g, unit, x, y, move_budget(g, unit) + CHARGE_EXTRA_MOVE);
}

ErrCode validate_aim(const GameState *g, int seat, int unit)
{
    ErrCode e = check_active(g, seat, unit, AP_PER_ACTIVATION); /* 瞄準完還要能射 */
    if (e != OK)
        return e;
    if (stats_of(&g->units[unit])->skill != SK_AIM || g->moved || g->aimed || g->shots > 0)
        return E_BAD_STATE;
    return OK;
}

ErrCode validate_heal(const GameState *g, int seat, int unit, int target)
{
    ErrCode e = check_active(g, seat, unit, 1);
    if (e != OK)
        return e;
    if (stats_of(&g->units[unit])->skill != SK_HEAL)
        return E_BAD_STATE;
    if (!is_ally(g, seat, target) || target == unit)
        return E_BAD_TARGET;
    if (unit_dist(g, unit, target) > HEAL_RANGE)
        return E_OUT_OF_RANGE;
    const Unit *t = &g->units[target];
    if (t->hp >= stats_of(t)->max_hp && !t->infected)
        return E_BAD_TARGET; /* 滿血又沒感染 */
    return OK;
}

ErrCode validate_mark(const GameState *g, int seat, int unit, int target)
{
    ErrCode e = check_active(g, seat, unit, 1);
    if (e != OK)
        return e;
    const UnitStats *s = stats_of(&g->units[unit]);
    if (s->skill != SK_MARK)
        return E_BAD_STATE;
    if (!is_enemy(g, seat, target) || g->units[target].marked)
        return E_BAD_TARGET;
    if (unit_dist(g, unit, target) > s->range)
        return E_OUT_OF_RANGE;
    return OK;
}

ErrCode validate_skill(const GameState *g, int seat, int unit, int target)
{
    ErrCode e = check_active(g, seat, unit, 1);
    if (e != OK)
        return e;
    const Unit *u = &g->units[unit];
    const UnitStats *s = stats_of(u);
    switch (s->skill) {
    case SK_COMMAND:
        if (!is_ally(g, seat, target) || target == unit)
            return E_BAD_TARGET;
        return unit_dist(g, unit, target) == 1 ? OK : E_OUT_OF_RANGE;
    case SK_WARCRY:
    case SK_FRENZY:
        return u->skill_used ? E_ALREADY_DONE : OK;
    case SK_EXPLODE:
        return OK;
    case SK_SPREAD:
        if (u->skill_used)
            return E_ALREADY_DONE;
        for (int i = 0; i < NUM_UNITS; i++)
            if (is_enemy(g, seat, i) && !g->units[i].infected && unit_dist(g, unit, i) <= 2)
                return OK;
        return E_BAD_TARGET; /* 附近沒有可以感染的敵人 */
    case SK_DRAIN:
        if (!is_enemy(g, seat, target) || !g->units[target].infected)
            return E_BAD_TARGET;
        return unit_dist(g, unit, target) <= s->range ? OK : E_OUT_OF_RANGE;
    default:
        return E_BAD_STATE; /* 王國的技能用各自的指令 */
    }
}

ErrCode validate_end(const GameState *g, int seat, int unit)
{
    return check_active(g, seat, unit, 0);
}

ErrCode validate_pass(const GameState *g, int seat)
{
    if (g->over)
        return E_BAD_STATE;
    if (g->turn_seat != seat)
        return E_NOT_YOUR_TURN;
    if (!g->counter || g->active_unit != -1)
        return E_BAD_STATE;
    return OK;
}

/* ---- 套用事件 ---- */

/* 決定下一個輪到誰；雙方都動完 → 回合結束（由 server 送 EV_ROUND） */
static int ready_count(const GameState *g, int seat)
{
    int n = 0;
    for (int i = seat * UNITS_PER_SEAT; i < (seat + 1) * UNITS_PER_SEAT; i++)
        n += unit_alive(&g->units[i]) && !g->units[i].done;
    return n;
}

/* 輪到 seat：這一輪可以連動「我方剩下人數 ÷ 對方剩下人數」（無條件進位）名 */
static void start_turn(GameState *g, int seat)
{
    int mine = ready_count(g, seat), theirs = ready_count(g, 1 - seat);
    g->turn_seat = seat;
    g->quota = theirs == 0 ? mine : (mine + theirs - 1) / theirs;
    if (g->quota < 1)
        g->quota = 1;
}

static void next_turn(GameState *g)
{
    /* 這一輪的名額還沒用完就繼續；不然換對方（對方都動完了就我方繼續）。第二版規則拿掉了反擊 */
    int cur = g->turn_seat, other = 1 - cur;
    g->counter = 0;
    if (--g->quota > 0 && can_activate_any(g, cur))
        return;
    start_turn(g, can_activate_any(g, other) ? other : cur);
}

static void finish_activation(GameState *g)
{
    Unit *u = &g->units[g->active_unit];
    if (!g->counter)
        u->done = 1;
    g->active_unit = -1;
    g->ap = 0;
    g->moved = 0;
    g->aimed = 0;
    g->shots = g->melees = 0;
    next_turn(g);
}

static void spend_ap(GameState *g)
{
    g->ap--;
    if (g->ap <= 0)
        finish_activation(g);
}

static void hurt(Unit *u, int dmg)
{
    u->hp -= dmg;
}

static void heal(Unit *u, int amount)
{
    int max = UNIT_STATS[u->type].max_hp;
    u->hp = u->hp + amount > max ? max : u->hp + amount;
}

/* 攻擊結果（ATTACK 與 CHARGE 共用）：扣血、感染、膿皮、波及、用掉加成 */
static void resolve_attack(GameState *g, const Event *ev, AttackKind kind)
{
    Unit *a = &g->units[ev->unit];
    Unit *t = &g->units[ev->target];
    if (ev->hit) {
        hurt(t, ev->dmg);
        if (ev->dmg > 0 && g->faction[a->owner_seat] == FAC_PLAGUE && unit_alive(t))
            t->infected = 1; /* 感染 */
    }
    if (kind == ATK_MELEE && (stats_of(t)->passive & PA_PUSSKIN) && unit_alive(a))
        a->infected = 1; /* 膿皮 */
    if (ev->splash >= 0)
        hurt(&g->units[ev->splash], 1); /* 狂斧 */
    a->buff_need = 0;
    a->buff_dmg = 0;
    if (kind == ATK_SHOOT) {
        g->shots++;
        g->aimed = 0; /* 瞄準只加強下一發 */
    } else {
        g->melees++;
    }
}

static void apply_skill(GameState *g, const Event *ev)
{
    Unit *u = &g->units[ev->unit];
    int seat = u->owner_seat;
    switch (stats_of(u)->skill) {
    case SK_COMMAND:
        g->units[ev->target].buff_need = -2;
        g->units[ev->target].buff_dmg = 2;
        break;
    case SK_WARCRY:
        u->skill_used = 1;
        for (int i = seat * UNITS_PER_SEAT; i < (seat + 1) * UNITS_PER_SEAT; i++)
            if (unit_alive(&g->units[i]) && distance(g->units[i].x, g->units[i].y, u->x, u->y) <= 2)
                g->units[i].move_bonus = 1;
        break;
    case SK_EXPLODE:
        for (int i = 0; i < NUM_UNITS; i++) {
            Unit *v = &g->units[i];
            if (i == ev->unit || !unit_alive(v) || chebyshev(v->x, v->y, u->x, u->y) > 1)
                continue;
            int d = ev->amount;
            if (g->faction[v->owner_seat] == FAC_PLAGUE && d >= 3)
                d -= 1; /* 腐皮 */
            hurt(v, d);
        }
        u->hp = 0;
        finish_activation(g); /* 自己炸掉了，這次啟動直接結束 */
        return;
    case SK_FRENZY:
        u->skill_used = 1;
        for (int i = seat * UNITS_PER_SEAT; i < (seat + 1) * UNITS_PER_SEAT; i++)
            if (unit_alive(&g->units[i]) && distance(g->units[i].x, g->units[i].y, u->x, u->y) <= 2)
                g->units[i].buff_dmg = 2;
        break;
    case SK_SPREAD:
        u->skill_used = 1;
        for (int i = 0; i < NUM_UNITS; i++) {
            Unit *v = &g->units[i];
            if (seat_of_unit(i) != seat && unit_alive(v) && distance(v->x, v->y, u->x, u->y) <= 2)
                v->infected = 1;
        }
        break;
    case SK_DRAIN:
        hurt(&g->units[ev->target], ev->amount);
        heal(&g->units[ev->aux], ev->amount);
        break;
    default:
        break;
    }
    spend_ap(g);
}

void apply_event(GameState *g, const Event *ev)
{
    g->followup = 0;
    switch (ev->type) {
    case EV_ACTIVATE: {
        Unit *u = &g->units[ev->unit];
        g->active_unit = ev->unit;
        g->ap = g->counter ? 1 : AP_PER_ACTIVATION;
        g->moved = 0;
        g->aimed = 0;
        g->shots = g->melees = 0;
        if (g->counter)
            u->countered = 1;
        if (stats_of(u)->passive & PA_REGEN)
            heal(u, 2); /* 再生 */
        break;
    }
    case EV_MOVE:
        g->units[ev->unit].x = ev->x;
        g->units[ev->unit].y = ev->y;
        g->moved = 1;
        spend_ap(g);
        break;
    case EV_ATTACK:
        resolve_attack(g, ev, ev->kind);
        spend_ap(g);
        break;
    case EV_CHARGE:
        g->units[ev->unit].x = ev->x;
        g->units[ev->unit].y = ev->y;
        g->moved = 1;
        resolve_attack(g, ev, ATK_MELEE);
        g->ap = 1; /* 衝鋒用掉整次啟動 */
        spend_ap(g);
        break;
    case EV_HEAL: {
        Unit *t = &g->units[ev->target];
        heal(t, ev->amount);
        t->infected = 0; /* 治療也會解除感染 */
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
    case EV_SKILL:
        apply_skill(g, ev);
        break;
    case EV_END_ACT:
        finish_activation(g);
        break;
    case EV_PASS:
        g->counter = 0;
        g->turn_seat = 1 - g->turn_seat; /* 交回還有隊員沒動的一方 */
        break;
    case EV_TIMEOUT:
        g->active_unit = ev->unit; /* 還沒選人時，等於這名隊員啟動後馬上結束 */
        finish_activation(g);
        break;
    case EV_FUMBLE:
        if (ev->target >= 0 && ev->amount > 0)
            hurt(&g->units[ev->target], ev->amount);
        /* 滑倒、武器脫手、或出糗的人自己倒下：這次行動直接結束 */
        if (g->active_unit == ev->unit &&
            (ev->aux == FUMBLE_SLIP || ev->aux == FUMBLE_THROW || !unit_alive(&g->units[ev->unit])))
            finish_activation(g);
        break;
    case EV_KNOCK: {
        Unit *u = &g->units[ev->unit];
        u->x = ev->x; /* 撞到東西時是停下來的那一格 */
        u->y = ev->y;
        if (ev->aux == KNOCK_DROWN)
            u->hp = 0;
        else if (ev->amount > 0)
            hurt(u, ev->amount);
        if (ev->aux == KNOCK_UNIT && ev->target >= 0)
            hurt(&g->units[ev->target], ev->amount);
        if (g->active_unit >= 0 && !unit_alive(&g->units[g->active_unit]))
            finish_activation(g); /* 撞到的剛好是正在行動的人而且撞死了 */
        break;
    }
    case EV_ROUND:
        g->score[0] = ev->score0;
        g->score[1] = ev->score1;
        g->round = ev->round + 1;
        g->turn_seat = 0;
        g->active_unit = -1;
        g->counter = 0;
        g->ap = 0;
        g->moved = 0;
        g->aimed = 0;
        g->shots = g->melees = 0;
        for (int i = 0; i < NUM_UNITS; i++) {
            Unit *u = &g->units[i];
            u->done = 0;
            u->marked = 0;
            u->countered = 0;
            u->move_bonus = 0;
            u->skill_used = 0;
            u->buff_need = 0;
            u->buff_dmg = 0;
        }
        start_turn(g, 0);
        break;
    case EV_GAME_OVER:
        g->over = 1;
        g->winner_seat = ev->winner_seat;
        g->active_unit = -1;
        g->ap = 0;
        g->counter = 0;
        break;
    }
    /* 輪到的一方已經沒人能動、另一方還有（例如被擊飛撞死了最後一個還沒動的人）：換手，不然會卡住 */
    if (!g->over && g->active_unit == -1 && !can_activate_any(g, g->turn_seat) &&
        can_activate_any(g, 1 - g->turn_seat))
        start_turn(g, 1 - g->turn_seat);
    /* 後面還有事件要來嗎（規則跟 server 的 attack_followup 一樣）：
     * 攻擊大失誤 → 糗事；命運值 5、6 而且目標還活著 → 擊飛；
     * 滑倒而且人還活著 → 滑一格；打到隊友而且隊友還活著 → 隊友被打飛 */
    if (ev->type == EV_ATTACK || ev->type == EV_CHARGE)
        g->followup = !ev->hit || (ev->need >= 5 && unit_alive(&g->units[ev->target]));
    else if (ev->type == EV_FUMBLE)
        g->followup = (ev->aux == FUMBLE_SLIP && unit_alive(&g->units[ev->unit])) ||
                      (ev->aux == FUMBLE_ALLY && ev->target >= 0 && unit_alive(&g->units[ev->target]));
    g->last_seq = ev->seq;
}
