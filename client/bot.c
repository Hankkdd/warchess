#include "bot.h"

#include <stdlib.h>
#include <string.h>

/* 第三版規則的 bot：給測試、平衡模擬用，也是「對電腦」的對手。
 *   1. 還沒做動作：列出所有合法的基本攻擊和技能，估算價值（期望傷害 × 命中率、治療量、控場），挑最好的
 *   2. 沒有值得做的動作：往目標（斬首模式下一半機會是敵方指揮官，不然是最近的敵人）走，
 *      射手停在打得到又不貼身的地方，盡量不吃藉機攻擊
 *   3. 都做完了就結束 */

static Cmd mk(CmdType t, int unit)
{
    return (Cmd){.type = t, .unit = unit};
}

static int enemy_of(const GameState *g, int seat, int i)
{
    return seat_of_unit(i) != seat && unit_alive(&g->units[i]);
}

static float dice_avg(Dice d)
{
    return d.n * (d.sides + 1) / 2.0f + d.bonus;
}

/* 命中機率：跟畫面上顯示的算法一樣 */
static float hit_p(const GameState *g, int a, int t, AttackKind kind)
{
    int need = hit_need(g, a, t, kind);
    float p = (float)(DICE_SIDES - need + 1) / DICE_SIDES;
    p = p < 0.05f ? 0.05f : p > 0.95f ? 0.95f : p;
    int m = attack_mode(g, a, t, kind);
    if (m > 0)
        p = 1 - (1 - p) * (1 - p);
    else if (m < 0)
        p = p * p;
    return p;
}

/* 打這個目標的價值：期望傷害，打得死再加分，斬首模式打指揮官再加 */
static float damage_value(const GameState *g, int seat, int t, float expected)
{
    const Unit *v = &g->units[t];
    float val = expected;
    if (expected >= v->hp)
        val += 5;
    if (g->mode == MODE_DECAP && commander_of(g, 1 - seat) == t)
        val *= 1.5f;
    return val;
}

static int missing_hp(const Unit *u)
{
    return stats_of(u)->max_hp - u->hp;
}

/* 估算一個技能施放在 (x,y) 的價值；不值得用就回傳 0 以下 */
static float skill_value(const GameState *g, int me, int slot, int x, int y)
{
    const Unit *u = &g->units[me];
    int seat = u->owner_seat;
    SkillId id = unit_skill(u, slot);
    int list[NUM_UNITS];
    int n = skill_targets(g, me, slot, x, y, list);
    int t = unit_at(g, x, y);
    float val = 0;
    int foes = 0, allies = 0;
    for (int i = 0; i < n; i++) {
        if (seat_of_unit(list[i]) == seat)
            allies++;
        else
            foes++;
    }
    switch (id) {
    case SK_SHIELD_BASH:
    case SK_FIRE_ARROW:
        return t >= 0 ? damage_value(g, seat, t, hit_p(g, me, t, id == SK_FIRE_ARROW ? ATK_SHOOT : ATK_MELEE) *
                                                    dice_avg(stats_of(u)->dmg)) + 3
                      : 0;
    case SK_TAUNT:
        return foes >= 2 ? 2.0f * foes : 0;
    case SK_PIERCE_SHOT:
        for (int i = 0; i < n; i++)
            val += (seat_of_unit(list[i]) == seat ? -1.0f : 1.0f) * hit_p(g, me, list[i], ATK_SHOOT) * 4.5f;
        return val;
    case SK_HEAL:
    case SK_ROT_HEAL: {
        if (t < 0)
            return 0;
        int miss = missing_hp(&g->units[t]);
        int dot = g->units[t].st[ST_POISON] || g->units[t].st[ST_BURN];
        return miss >= 5 || dot ? (miss < 8.5f ? miss : 8.5f) + (dot ? 3 : 0) : 0;
    }
    case SK_HOLY_LIGHT:
        for (int i = 0; i < n; i++) {
            if (seat_of_unit(list[i]) == seat) {
                int miss = missing_hp(&g->units[list[i]]);
                val += miss < 2.5f ? miss : 2.5f;
            } else {
                val += damage_value(g, seat, list[i], 7);
            }
        }
        return val;
    case SK_MARK:
        return t >= 0 ? 3 : 0;
    case SK_TUMBLE: {
        /* 被貼身而且血不多時才翻滾脫身 */
        int threatened = 0;
        for (int i = 0; i < NUM_UNITS; i++)
            if (enemy_of(g, seat, i) && distance(g->units[i].x, g->units[i].y, u->x, u->y) == 1)
                threatened = 1;
        return threatened && u->hp * 2 < stats_of(u)->max_hp ? 4 : 0;
    }
    case SK_QUAKE:
        return foes ? 5.5f * foes : 0;
    case SK_COMMAND:
        return t >= 0 && !g->units[t].done ? 3 : 0;
    case SK_SHIELD_WALL:
    case SK_GUARD:
        for (int i = 0; i < NUM_UNITS; i++)
            if (enemy_of(g, seat, i) && distance(g->units[i].x, g->units[i].y, u->x, u->y) <= 4)
                return 2.5f;
        return 0;
    case SK_BLAST:
    case SK_FIREBALL:
        for (int i = 0; i < n; i++)
            val += seat_of_unit(list[i]) == seat ? -9 : damage_value(g, seat, list[i], 9);
        return foes ? val : 0;
    case SK_SCATTER:
        for (int i = 0; i < n; i++)
            val += damage_value(g, seat, list[i], 5.5f);
        return val;
    case SK_FROST:
    case SK_MIASMA:
    case SK_POISON_RAIN:
        for (int i = 0; i < n; i++)
            val += damage_value(g, seat, list[i], id == SK_FROST ? 4.5f : id == SK_MIASMA ? 6.5f : 6.5f);
        return val;
    case SK_VOMIT:
        return 4.0f * foes;
    case SK_THUNDER:
    case SK_THROW_ROCK:
    case SK_THROW_AXE:
    case SK_PIN: {
        if (t < 0)
            return 0;
        float avg = id == SK_THUNDER ? 9 : id == SK_THROW_ROCK ? 7 : id == SK_THROW_AXE ? 5.5f : 2.5f;
        return damage_value(g, seat, t, hit_p(g, me, t, ATK_SHOOT) * avg) + (id == SK_PIN ? 2 : 0);
    }
    case SK_WARCRY: {
        int fresh = 0;
        for (int i = 0; i < n; i++)
            fresh += !g->units[list[i]].done || list[i] == me;
        return fresh >= 3 ? 1.5f * fresh : 0;
    }
    case SK_RUSH: {
        unsigned char mark[MAP_H][MAP_W];
        skill_tiles(g, me, slot, x, y, mark);
        for (int i = 0; i < NUM_UNITS; i++) /* 直線上有沒有敵人會被撞到 */
            if (enemy_of(g, seat, i) && !g->units[i].st[ST_HIDDEN] && mark[g->units[i].y][g->units[i].x])
                return damage_value(g, seat, i, hit_p(g, me, i, ATK_MELEE) * 10.5f) + 2;
        return 0;
    }
    case SK_FRENZY:
        return t >= 0 ? damage_value(g, seat, t, hit_p(g, me, t, ATK_MELEE) * (dice_avg(stats_of(u)->dmg) + 3.5f)) - 2
                      : 0;
    case SK_OIL:
        return foes >= 2 ? 2.0f * (foes - allies) : 0;
    case SK_EXPLODE:
        for (int i = 0; i < n; i++)
            val += seat_of_unit(list[i]) == seat ? -9 : damage_value(g, seat, list[i], 9);
        return foes >= 2 ? val - 4 : 0;
    case SK_HURL: {
        if (t < 0)
            return 0;
        int px, py, hit, drown;
        push_result(g, t, u->x, u->y, 2, &px, &py, &hit, &drown);
        return hit_p(g, me, t, ATK_MELEE) * (damage_value(g, seat, t, 7.0f) + (drown ? 20 : hit != -1 ? 5 : 3) + 2);
    }
    case SK_CHAIN: {
        if (t < 0)
            return 0;
        int extra = 0;
        for (int i = 0; i < NUM_UNITS && extra < 2; i++)
            if (i != t && enemy_of(g, seat, i) &&
                distance(g->units[i].x, g->units[i].y, g->units[t].x, g->units[t].y) <= 2)
                extra++;
        return damage_value(g, seat, t, 7) + 3.5f * extra;
    }
    case SK_DEVOUR:
        return t >= 0 ? hit_p(g, me, t, ATK_MELEE) * damage_value(g, seat, t, 7) * 1.5f : 0;
    case SK_STEALTH:
        for (int i = 0; i < NUM_UNITS; i++)
            if (enemy_of(g, seat, i) && distance(g->units[i].x, g->units[i].y, u->x, u->y) <= 5)
                return u->st[ST_HIDDEN] ? 0 : 4;
        return 0;
    case SK_BACKSTAB:
        return t >= 0 ? damage_value(g, seat, t, hit_p(g, me, t, ATK_MELEE) * dice_avg(stats_of(u)->dmg) * 1.7f) + 2 : 0;
    default:
        return 0;
    }
}

/* 找出最好的動作（基本攻擊或技能）；沒有值得做的就回傳 0 */
static int best_action(const GameState *g, int me, Cmd *out, float *best_val)
{
    const Unit *u = &g->units[me];
    int seat = u->owner_seat;
    float best = 0.5f;
    int found = 0;
    /* 基本攻擊 */
    AttackKind kind = stats_of(u)->range > 0 ? ATK_SHOOT : ATK_MELEE;
    for (int t = 0; t < NUM_UNITS; t++) {
        ErrCode e = kind == ATK_SHOOT ? validate_shoot(g, seat, me, t) : validate_melee(g, seat, me, t);
        if (e != OK)
            continue;
        float v = damage_value(g, seat, t, hit_p(g, me, t, kind) * dice_avg(stats_of(u)->dmg));
        if (v > best) {
            best = v;
            *out = mk(kind == ATK_SHOOT ? CMD_SHOOT : CMD_MELEE, me);
            out->target = t;
            found = 1;
        }
    }
    /* 技能：每一格都試（地圖只有 117 格） */
    for (int slot = 0; slot < SKILL_SLOTS; slot++) {
        if (unit_skill(u, slot) == SK_NONE || u->cd[slot] > 0)
            continue;
        for (int y = 0; y < MAP_H; y++)
            for (int x = 0; x < MAP_W; x++) {
                if (validate_skill(g, seat, me, slot, x, y) != OK)
                    continue;
                float v = skill_value(g, me, slot, x, y);
                if (v > best) {
                    best = v;
                    *out = mk(CMD_SKILL, me);
                    out->slot = slot;
                    out->x = x;
                    out->y = y;
                    found = 1;
                }
            }
    }
    *best_val = best;
    return found;
}

/* 走路的距離圖：cost[y][x] = 從 (x,y) 走到最近一個來源要花多少移動力（照地形，河流不能走，不管單位擋路）。
 * 只用直線距離的話，bot 站在河岸會卡住：繞路時直線距離暫時變遠，就不走了。 */
typedef struct {
    int cost[MAP_H][MAP_W];
} PathMap;

static void path_map(const GameState *g, const int src[NUM_UNITS], int n, PathMap *pm)
{
    int done[MAP_H][MAP_W] = {{0}};
    for (int y = 0; y < MAP_H; y++)
        for (int x = 0; x < MAP_W; x++)
            pm->cost[y][x] = 1000;
    for (int i = 0; i < n; i++)
        pm->cost[g->units[src[i]].y][g->units[src[i]].x] = 0;
    for (;;) { /* 117 格，直接每次挑最小的就好 */
        int bx = -1, by = -1, best = 1000;
        for (int y = 0; y < MAP_H; y++)
            for (int x = 0; x < MAP_W; x++)
                if (!done[y][x] && pm->cost[y][x] < best) {
                    best = pm->cost[y][x];
                    bx = x;
                    by = y;
                }
        if (bx < 0)
            return;
        done[by][bx] = 1;
        static const int DX[4] = {1, -1, 0, 0}, DY[4] = {0, 0, 1, -1};
        for (int k = 0; k < 4; k++) {
            int nx = bx + DX[k], ny = by + DY[k];
            if (!in_bounds(nx, ny))
                continue;
            int step = TILE_MOVE_COST[g->map.tiles[by][bx]]; /* 反方向走：進入 (bx,by) 的花費 */
            if (step <= 0 || TILE_MOVE_COST[g->map.tiles[ny][nx]] <= 0)
                continue;
            if (best + step < pm->cost[ny][nx])
                pm->cost[ny][nx] = best + step;
        }
    }
}

/* 目標：斬首模式下 want_boss 時是敵方指揮官，不然是所有敵人（取最近的） */
static void goal_map(const GameState *g, int seat, int want_boss, PathMap *pm)
{
    int src[NUM_UNITS], n = 0;
    int boss = commander_of(g, 1 - seat);
    if (want_boss && g->mode == MODE_DECAP && boss >= 0 && unit_alive(&g->units[boss]))
        src[n++] = boss;
    else
        for (int t = 0; t < NUM_UNITS; t++)
            if (enemy_of(g, seat, t))
                src[n++] = t;
    path_map(g, src, n, pm);
}

/* 最近的敵人直線距離（射程用） */
static int nearest_enemy(const GameState *g, int seat, int x, int y)
{
    int best = 1000;
    for (int t = 0; t < NUM_UNITS; t++)
        if (enemy_of(g, seat, t)) {
            int d = distance(x, y, g->units[t].x, g->units[t].y);
            if (d < best)
                best = d;
        }
    return best;
}

/* 站在 (x,y) 的評分（越小越好）：近戰貼上去；射手保持在射程內又不貼身；離開敵人身邊會被藉機攻擊要扣分 */
static int spot_score(const GameState *g, int me, int x, int y, const PathMap *pm)
{
    const Unit *u = &g->units[me];
    int seat = u->owner_seat;
    int walk = pm->cost[y][x];
    int range = stats_of(u)->range;
    int s;
    if (range > 0) {
        int d = nearest_enemy(g, seat, x, y);
        s = d == 1 ? 6 : d <= range ? 0 : walk * 2;
    } else {
        s = walk * 4;
    }
    int r[NUM_UNITS];
    s += reactions_leaving(g, me, x, y, r) * 8;
    return s;
}

Cmd bot_pick(const GameState *g, unsigned *seed)
{
    int seat = g->turn_seat;
    if (g->active_unit == -1) {
        /* 選人：離敵人最近的優先（偶爾隨機，免得每次都一樣） */
        int choices[UNITS_PER_SEAT], n = 0, best = -1, best_d = 1 << 20;
        for (int u = seat * UNITS_PER_SEAT; u < (seat + 1) * UNITS_PER_SEAT; u++) {
            if (validate_activate(g, seat, u) != OK)
                continue;
            choices[n++] = u;
            int d = nearest_enemy(g, seat, g->units[u].x, g->units[u].y);
            if (d < best_d) {
                best_d = d;
                best = u;
            }
        }
        if (n == 0)
            return mk(CMD_ACTIVATE, seat * UNITS_PER_SEAT);
        return mk(CMD_ACTIVATE, rand_r(seed) % 3 == 0 ? choices[rand_r(seed) % n] : best);
    }

    int me = g->active_unit;
    const Unit *u = &g->units[me];
    Cmd c;
    float val;
    if (!g->acted && best_action(g, me, &c, &val))
        return c;

    /* 移動：只在變得更好時才走，避免來回晃 */
    if (g->move_left > 0) {
        int want_boss = (me + g->round) % 2 == 0; /* 一半的人去找指揮官（固定，不會每步換目標） */
        static _Thread_local PathMap pm; /* server 上多個房間的 bot 可能同時算 */
        goal_map(g, seat, want_boss, &pm);
        int bx = -1, by = -1, bs = spot_score(g, me, u->x, u->y, &pm) * 4; /* ×4 再加一點亂數打破平手 */
        if (g->acted && stats_of(u)->range == 0)
            bs = -1; /* 近戰打完就留在原地，不要走開吃藉機攻擊 */
        for (int y = 0; y < MAP_H; y++)
            for (int x = 0; x < MAP_W; x++) {
                if (validate_move(g, seat, me, x, y) != OK)
                    continue;
                int sc = spot_score(g, me, x, y, &pm) * 4 + (int)(rand_r(seed) % 3);
                if (sc < bs) {
                    bs = sc;
                    bx = x;
                    by = y;
                }
            }
        if (bx >= 0) {
            c = mk(CMD_MOVE, me);
            c.x = bx;
            c.y = by;
            return c;
        }
    }
    return mk(CMD_END_ACTIVATION, me);
}

int bot_waiting_for_server(const GameState *g)
{
    if (g->over)
        return 0;
    if (g->mode == MODE_DECAP) /* 斬首：指揮官剛倒下，server 接著會送對局結束 */
        for (int seat = 0; seat < NUM_SEATS; seat++) {
            int c = commander_of(g, seat);
            if (c >= 0 && !unit_alive(&g->units[c]))
                return 1;
        }
    return g->expect > 0 || game_round_over(g) || seat_wiped_out(g, 0) || seat_wiped_out(g, 1) ||
           g->round > MAX_ROUNDS;
}
