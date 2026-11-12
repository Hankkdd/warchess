#include "game.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- 數值表（調平衡改這裡；設計說明見 docs/rules_v3.md） ---- */

#define D(n, s, b) {n, s, b}

/* 每個兵種一種基本攻擊（range > 0 是射擊，0 是近戰）加兩個技能。標「不用」的兵種不在陣容裡，
 * 留著是為了協定裡的名字還認得。
 *  name              label        faction        hp  mv rng dmg           atk ac ctrl skills */
const UnitStats UNIT_STATS[UNIT_TYPE_COUNT] = {
    [U_SWORDSMAN]    = {"SWORDSMAN", "劍士", FAC_KINGDOM, 30, 3, 0, D(1, 8, 3), 6, 17, 2, {SK_SHIELD_BASH, SK_TAUNT}},
    [U_LONGBOW]      = {"LONGBOW", "長弓手", FAC_KINGDOM, 14, 3, 6, D(1, 8, 2), 6, 13, 2, {SK_FIRE_ARROW, SK_PIERCE_SHOT}},
    [U_PRIEST]       = {"PRIEST", "牧師", FAC_KINGDOM, 16, 3, 0, D(1, 6, 2), 4, 15, 2, {SK_HEAL, SK_HOLY_LIGHT}},
    [U_RANGER]       = {"RANGER", "遊俠", FAC_KINGDOM, 16, 4, 0, D(2, 4, 2), 5, 14, 2, {SK_MARK, SK_TUMBLE}},

    [U_DW_CAPTAIN]   = {"DW_CAPTAIN", "鐵衛隊長", FAC_DWARF, 30, 3, 0, D(1, 10, 2), 5, 16, 2, {SK_QUAKE, SK_COMMAND}},
    [U_DW_SHIELD]    = {"DW_SHIELD", "盾衛", FAC_DWARF, 26, 2, 0, D(1, 6, 2), 4, 18, 2, {SK_SHIELD_WALL, SK_GUARD}},
    [U_DW_GUNNER]    = {"DW_GUNNER", "火銃手", FAC_DWARF, 14, 3, 5, D(1, 12, 0), 5, 13, 1, {SK_BLAST, SK_SCATTER}},
    [U_DW_RUNESMITH] = {"DW_RUNESMITH", "符文匠", FAC_DWARF, 16, 3, 0, D(1, 8, 0), 4, 14, 1, {SK_FROST, SK_THUNDER}},
    [U_DW_BERSERKER] = {"DW_BERSERKER", "斧狂戰士", FAC_DWARF, 18, 4, 0, D(1, 6, 1), 5, 13, 1, {SK_NONE, SK_NONE}}, /* 不用 */

    [U_GS_WARBOSS]   = {"GS_WARBOSS", "戰酋", FAC_GREENSKIN, 28, 4, 0, D(1, 12, 2), 6, 15, 2, {SK_WARCRY, SK_RUSH}},
    [U_GS_GOBLIN]    = {"GS_GOBLIN", "自爆哥布林", FAC_GREENSKIN, 8, 4, 0, D(1, 4, 1), 3, 11, 0, {SK_OIL, SK_EXPLODE}},
    [U_GS_AXE]       = {"GS_AXE", "獸人斧手", FAC_GREENSKIN, 16, 4, 0, D(1, 8, 2), 4, 12, 1, {SK_THROW_AXE, SK_FRENZY}},
    [U_GS_SPEAR]     = {"GS_SPEAR", "投矛手", FAC_GREENSKIN, 11, 3, 4, D(1, 6, 0), 4, 12, 1, {SK_NONE, SK_NONE}}, /* 不用 */
    [U_GS_TROLL]     = {"GS_TROLL", "洞穴巨魔", FAC_GREENSKIN, 30, 3, 0, D(2, 6, 3), 5, 13, 1, {SK_THROW_ROCK, SK_HURL}},
    [U_GS_SHAMAN]    = {"GS_SHAMAN", "薩滿", FAC_GREENSKIN, 14, 3, 4, D(1, 8, 0), 4, 12, 1, {SK_FIREBALL, SK_CHAIN}},

    [U_PL_PRIEST]    = {"PL_PRIEST", "疫病醫生", FAC_PLAGUE, 28, 3, 4, D(1, 6, 0), 4, 14, 2, {SK_MIASMA, SK_ROT_HEAL}},
    [U_PL_HULK]      = {"PL_HULK", "腐屍巨漢", FAC_PLAGUE, 36, 2, 0, D(2, 6, 2), 5, 12, 2, {SK_VOMIT, SK_DEVOUR}},
    [U_PL_BANNER]    = {"PL_BANNER", "瘟疫旗手", FAC_PLAGUE, 16, 3, 0, D(1, 6, 0), 4, 13, 1, {SK_NONE, SK_NONE}}, /* 不用 */
    [U_PL_ARCHER]    = {"PL_ARCHER", "毒箭手", FAC_PLAGUE, 13, 3, 6, D(1, 6, 0), 5, 12, 1, {SK_POISON_RAIN, SK_PIN}},
    [U_PL_LEECH]     = {"PL_LEECH", "屍蛆術士", FAC_PLAGUE, 13, 3, 3, D(1, 4, 0), 4, 12, 1, {SK_NONE, SK_NONE}}, /* 不用 */
    [U_PL_ASSASSIN]  = {"PL_ASSASSIN", "骨刃刺客", FAC_PLAGUE, 14, 4, 0, D(1, 6, 3), 6, 14, 1, {SK_STEALTH, SK_BACKSTAB}},
};

/*            name             label       desc                                                             cd target     rng area         affects */
const SkillInfo SKILLS[SKILL_COUNT] = {
    [SK_NONE] = {"NONE", "", "", 0, TGT_SELF, 0, AREA_ONE, 0},
    [SK_SHIELD_BASH] = {"SHIELD_BASH", "盾擊", "近戰攻擊；命中後把目標推退 2 格並倒地", 2, TGT_ENEMY, 1, AREA_ONE, 1},
    [SK_TAUNT] = {"TAUNT", "嘲諷", "周圍 2 步內的敵人，下次攻擊只能打劍士（打得到的話）", 3, TGT_SELF, 0, AREA_AROUND2, 1},
    [SK_FIRE_ARROW] = {"FIRE_ARROW", "火焰箭", "射擊；命中後目標著火 2 次", 2, TGT_ENEMY, 6, AREA_ONE, 1},
    [SK_PIERCE_SHOT] = {"PIERCE_SHOT", "穿透箭", "往一個方向射穿 6 格，直線上每個人（敵我不分）各擲一次命中，1d8", 3, TGT_LINE, 6, AREA_LINE, 3},
    [SK_HEAL] = {"HEAL", "治療", "3 格內一名隊友回 1d8+4，並解除中毒、著火", 2, TGT_ALLY, 3, AREA_ONE, 2},
    [SK_HOLY_LIGHT] = {"HOLY_LIGHT", "聖光", "5 格內十字範圍：敵人受 2d6，隊友回 1d4", 3, TGT_TILE, 5, AREA_CROSS, 3},
    [SK_MARK] = {"MARK", "標記", "5 格內一名敵人被標記到回合結束，攻擊它有優勢", 2, TGT_ENEMY, 5, AREA_ONE, 1},
    [SK_TUMBLE] = {"TUMBLE", "翻滾", "移動到 3 步內走得到的空格，不會被藉機攻擊，並隱身", 2, TGT_TILE, 3, AREA_ONE, 0},
    [SK_QUAKE] = {"QUAKE", "震地", "周圍 8 格的敵人受 1d6 並倒地", 3, TGT_SELF, 0, AREA_AROUND1, 1},
    [SK_COMMAND] = {"COMMAND", "號令", "3 格內一名隊友，下次攻擊命中 +2、傷害 +2（到回合結束）", 2, TGT_ALLY, 3, AREA_ONE, 2},
    [SK_SHIELD_WALL] = {"SHIELD_WALL", "盾牆", "到下次啟動前 AC +3，相鄰隊友被射擊時射擊方劣勢", 2, TGT_SELF, 0, AREA_ONE, 0},
    [SK_GUARD] = {"GUARD", "守備", "到下次啟動前，敵人一走進相鄰格就被藉機攻擊", 3, TGT_SELF, 0, AREA_ONE, 0},
    [SK_BLAST] = {"BLAST", "爆破彈", "5 格內一格加周圍 8 格：2d6 並著火 2 次（敵我不分）", 3, TGT_TILE, 5, AREA_R1, 3},
    [SK_SCATTER] = {"SCATTER", "散彈", "往相鄰的方向開火：前方 3 格寬、2 格深的敵人各受 1d8 並推退 1 格", 2, TGT_TILE, 1, AREA_CONE, 1},
    [SK_FROST] = {"FROST", "冰霜符文", "4 格內一格加周圍 8 格：敵人受 1d4 並減速 2 次", 2, TGT_TILE, 4, AREA_R1, 1},
    [SK_THUNDER] = {"THUNDER", "雷擊符文", "4 格內一名敵人：擲命中，2d8", 3, TGT_ENEMY, 4, AREA_ONE, 1},
    [SK_WARCRY] = {"WARCRY", "戰嚎", "周圍 2 步內的隊友（含自己）到回合結束移動 +2、命中 +1", 3, TGT_SELF, 0, AREA_AROUND2, 2},
    [SK_RUSH] = {"RUSH", "蠻衝", "往一個方向衝最多 4 格（不被藉機攻擊），撞到第一個敵人時擲命中，1d12+4 並推退 1 格", 2, TGT_LINE, 4, AREA_LINE, 1},
    [SK_THROW_AXE] = {"THROW_AXE", "擲斧", "3 格內一名敵人：擲命中，1d6+2", 2, TGT_ENEMY, 3, AREA_ONE, 1},
    [SK_FRENZY] = {"FRENZY", "狂暴", "近戰攻擊，傷害多 1d6；自己受 2", 3, TGT_ENEMY, 1, AREA_ONE, 1},
    [SK_OIL] = {"OIL", "丟油罐", "3 格內一格加周圍 8 格：範圍內的人滑倒（倒地），敵我不分", 2, TGT_TILE, 3, AREA_R1, 3},
    [SK_EXPLODE] = {"EXPLODE", "自爆", "周圍 8 格所有人受 2d6+2（敵我不分），自己陣亡", 99, TGT_SELF, 0, AREA_AROUND1, 3},
    [SK_THROW_ROCK] = {"THROW_ROCK", "擲石", "4 格內一名敵人：擲命中，2d6", 2, TGT_ENEMY, 4, AREA_ONE, 1},
    [SK_HURL] = {"HURL", "抓扔", "把相鄰一名敵人往後丟 2 格並倒地，受 2d6；撞到東西另外受傷，丟進河裡淘汰", 3, TGT_ENEMY, 1, AREA_ONE, 1},
    [SK_FIREBALL] = {"FIREBALL", "綠火球", "4 格內一格加周圍 8 格：2d6 並著火 2 次（敵我不分）", 3, TGT_TILE, 4, AREA_R1, 3},
    [SK_CHAIN] = {"CHAIN", "閃電鏈", "4 格內一名敵人受 2d6，再彈到它 2 格內最多兩名敵人各 1d6", 3, TGT_ENEMY, 4, AREA_ONE, 1},
    [SK_MIASMA] = {"MIASMA", "毒霧", "4 格內一格加周圍 8 格：敵人受 1d4 並中毒 3 次", 3, TGT_TILE, 4, AREA_R1, 1},
    [SK_ROT_HEAL] = {"ROT_HEAL", "腐化治療", "3 格內一名隊友回 1d8+4", 2, TGT_ALLY, 3, AREA_ONE, 2},
    [SK_VOMIT] = {"VOMIT", "嘔吐", "往相鄰的方向：前方 3 格寬、2 格深的敵人中毒 3 次", 2, TGT_TILE, 1, AREA_CONE, 1},
    [SK_DEVOUR] = {"DEVOUR", "吞噬", "近戰攻擊（2d6）；命中就回復同樣多的血", 3, TGT_ENEMY, 1, AREA_ONE, 1},
    [SK_STEALTH] = {"STEALTH", "潛行", "隱身 2 回合：不能被選為目標，下次攻擊有優勢", 3, TGT_SELF, 0, AREA_ONE, 0},
    [SK_BACKSTAB] = {"BACKSTAB", "背刺", "近戰攻擊；在隱身狀態下傷害骰擲兩次", 2, TGT_ENEMY, 1, AREA_ONE, 1},
    [SK_POISON_RAIN] = {"POISON_RAIN", "毒雨", "6 格內一格加周圍 8 格：敵人受 1d6 並中毒 2 次", 3, TGT_TILE, 6, AREA_R1, 1},
    [SK_PIN] = {"PIN", "定身箭", "6 格內一名敵人：擲命中，1d4，命中就定身", 2, TGT_ENEMY, 6, AREA_ONE, 1},
};

/* 擊殺分：每個陣營全滅時對方拿到的總分都是 8，人少的陣營每名比較值錢；自爆哥布林是 0 */
const int KILL_VALUE[UNIT_TYPE_COUNT] = {
    [U_SWORDSMAN] = 2,  [U_LONGBOW] = 2,     [U_PRIEST] = 2,       [U_RANGER] = 2,
    [U_DW_CAPTAIN] = 2, [U_DW_SHIELD] = 2,   [U_DW_GUNNER] = 1,    [U_DW_RUNESMITH] = 1, [U_DW_BERSERKER] = 1,
    [U_GS_WARBOSS] = 2, [U_GS_GOBLIN] = 0,   [U_GS_AXE] = 1,       [U_GS_SPEAR] = 1,     [U_GS_TROLL] = 2,
    [U_GS_SHAMAN] = 1,  [U_PL_PRIEST] = 2,   [U_PL_HULK] = 2,      [U_PL_BANNER] = 1,    [U_PL_ARCHER] = 1,
    [U_PL_LEECH] = 1,   [U_PL_ASSASSIN] = 1,
};

const char *const UNIT_DESC[UNIT_TYPE_COUNT] = {
    [U_SWORDSMAN] = "指揮官。高護甲的近戰，把敵人推開、吸引火力",
    [U_LONGBOW] = "長射程輸出；超過射程一半時劣勢",
    [U_PRIEST] = "補師，也能用聖光打一片",
    [U_RANGER] = "標記目標給全隊打，翻滾脫身",
    [U_DW_CAPTAIN] = "指揮官。震倒周圍的敵人、強化隊友",
    [U_DW_SHIELD] = "護甲最高的坦克，擋路、保護後排",
    [U_DW_GUNNER] = "一發很痛（1d12），還有範圍爆破",
    [U_DW_RUNESMITH] = "冰霜減速、雷擊重擊",
    [U_DW_BERSERKER] = "（第三版不在陣容裡）",
    [U_GS_WARBOSS] = "指揮官。戰嚎讓全隊衝更遠，蠻衝撞進敵陣",
    [U_GS_GOBLIN] = "便宜的消耗品：丟油罐讓人滑倒，或衝進人群自爆",
    [U_GS_AXE] = "近戰雜兵，靠圍毆提高命中",
    [U_GS_SPEAR] = "（第三版不在陣容裡）",
    [U_GS_TROLL] = "血厚的近戰，能把敵人丟出去（丟進河裡直接淘汰）",
    [U_GS_SHAMAN] = "遠程法術：火球、閃電鏈",
    [U_PL_PRIEST] = "指揮官。毒霧讓一片敵人中毒，也能治療",
    [U_PL_HULK] = "血量最多的肉盾，嘔吐毒液、吞噬回血",
    [U_PL_BANNER] = "（第三版不在陣容裡）",
    [U_PL_ARCHER] = "長射程，毒雨、定身箭",
    [U_PL_LEECH] = "（第三版不在陣容裡）",
    [U_PL_ASSASSIN] = "潛行接背刺，專殺落單的",
};

const char *const FACTION_DESC[FACTION_COUNT] = {
    [FAC_KINGDOM] = "王國遊騎隊：4 名精英；聖甲（受到的傷害 −1，最少 1）",
    [FAC_DWARF] = "矮人鐵衛：高護甲；頑強（被推的距離 −1）",
    [FAC_GREENSKIN] = "綠皮戰幫：8 人；圍毆（目標身邊每多一名其他綠皮，命中 +1，最多 +2）",
    [FAC_PLAGUE] = "腐沼教團：感染（基本攻擊命中就讓目標中毒 2 次）",
};

const FactionInfo FACTIONS[FACTION_COUNT] = {
    [FAC_KINGDOM] = {"KINGDOM", "王國遊騎隊", 4, {U_SWORDSMAN, U_LONGBOW, U_PRIEST, U_RANGER}},
    [FAC_DWARF] = {"DWARF", "矮人鐵衛", 5, {U_DW_SHIELD, U_DW_CAPTAIN, U_DW_SHIELD, U_DW_GUNNER, U_DW_RUNESMITH}},
    [FAC_GREENSKIN] = {"GREENSKIN", "綠皮戰幫", 8,
                       {U_GS_WARBOSS, U_GS_AXE, U_GS_AXE, U_GS_TROLL, U_GS_GOBLIN, U_GS_GOBLIN, U_GS_AXE, U_GS_SHAMAN}},
    [FAC_PLAGUE] = {"PLAGUE", "腐沼教團", 6, {U_PL_HULK, U_PL_PRIEST, U_PL_ASSASSIN, U_PL_ASSASSIN, U_PL_ARCHER, U_PL_ARCHER}},
};

const int TILE_MOVE_COST[TILE_TYPE_COUNT] = {
    [TILE_PLAIN] = 1,
    [TILE_FOREST] = 2,
    [TILE_MOUNTAIN] = 3,
    [TILE_RIVER] = 0,
};

const char *status_label(Status s)
{
    static const char *names[ST_COUNT] = {
        [ST_PRONE] = "倒地", [ST_BURN] = "著火", [ST_POISON] = "中毒", [ST_SLOW] = "減速",
        [ST_ROOT] = "定身",  [ST_HIDDEN] = "隱身", [ST_TAUNT] = "被嘲諷", [ST_MARK] = "被標記",
        [ST_WALL] = "盾牆",  [ST_GUARD] = "守備", [ST_BUFF] = "號令",  [ST_RALLY] = "戰嚎",
    };
    return (unsigned)s < ST_COUNT ? names[s] : "";
}

static const char *MODE_NAMES[MODE_COUNT] = {"DECAP", "WIPE"};
static const char *MODE_LABELS[MODE_COUNT] = {"斬首", "殲滅"};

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

int chebyshev(int x1, int y1, int x2, int y2)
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
            if (!in_bounds(nx, ny) || TILE_MOVE_COST[g->map.tiles[ny][nx]] == 0)
                continue;
            int other = unit_at(g, nx, ny);
            if (other >= 0 && g->units[other].owner_seat != u->owner_seat)
                continue; /* 敵人擋路；隊友可以穿過去（不能停在那格，validate_move 會擋） */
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

/* 綠皮圍毆：目標身邊每多一名其他綠皮（不含攻擊者），命中 +1，最多 +2 */
static int gang_bonus(const GameState *g, int attacker, int target)
{
    if (faction_of(g, attacker) != FAC_GREENSKIN)
        return 0;
    const Unit *t = &g->units[target];
    int n = 0;
    for (int i = 0; i < NUM_UNITS; i++) {
        const Unit *u = &g->units[i];
        if (i != attacker && unit_alive(u) && u->owner_seat == g->units[attacker].owner_seat &&
            distance(u->x, u->y, t->x, t->y) == 1)
            n++;
    }
    return n > 2 ? 2 : n;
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

static void next_turn(GameState *g)
{
    /* 這一輪的名額還沒用完就繼續；不然換對方（對方都動完了就我方繼續） */
    int cur = g->turn_seat, other = 1 - cur;
    if (--g->quota > 0 && can_activate_any(g, cur))
        return;
    start_turn(g, can_activate_any(g, other) ? other : cur);
}

/* ---- 第三版規則：查詢 ---- */

SkillId unit_skill(const Unit *u, int slot)
{
    if (slot < 0 || slot >= SKILL_SLOTS)
        return SK_NONE;
    return stats_of(u)->skills[slot];
}

int move_budget(const GameState *g, int unit)
{
    const Unit *u = &g->units[unit];
    int mv = stats_of(u)->move + (u->st[ST_RALLY] ? 2 : 0) - (u->st[ST_SLOW] ? 2 : 0);
    return mv < 0 ? 0 : mv;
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

int targetable(const GameState *g, int seat, int target)
{
    return valid_unit_id(target) && unit_alive(&g->units[target]) && seat_of_unit(target) != seat &&
           !g->units[target].st[ST_HIDDEN];
}

int effective_ac(const GameState *g, int unit)
{
    const Unit *u = &g->units[unit];
    return stats_of(u)->ac + (u->st[ST_WALL] ? 3 : 0);
}

int attack_bonus(const GameState *g, int attacker, int target, AttackKind kind)
{
    (void)kind;
    const Unit *a = &g->units[attacker];
    int b = stats_of(a)->atk + gang_bonus(g, attacker, target);
    if (a->st[ST_BUFF])
        b += 2; /* 號令 */
    if (a->st[ST_RALLY])
        b += 1; /* 戰嚎 */
    if (a->st[ST_POISON])
        b -= 2; /* 中毒 */
    return b;
}

int hit_need(const GameState *g, int attacker, int target, AttackKind kind)
{
    int need = effective_ac(g, target) - attack_bonus(g, attacker, target, kind);
    return need < 2 ? 2 : need > 20 ? 20 : need; /* 擲 1 一定沒中、擲 20 一定命中 */
}

/* 目標旁邊有開著盾牆的隊友（射擊時射擊方劣勢） */
static int behind_wall(const GameState *g, int target)
{
    const Unit *t = &g->units[target];
    for (int i = 0; i < NUM_UNITS; i++) {
        const Unit *u = &g->units[i];
        if (i != target && unit_alive(u) && u->owner_seat == t->owner_seat && u->st[ST_WALL] &&
            distance(u->x, u->y, t->x, t->y) == 1)
            return 1;
    }
    return 0;
}

int attack_mode(const GameState *g, int attacker, int target, AttackKind kind)
{
    const Unit *a = &g->units[attacker];
    const Unit *t = &g->units[target];
    int adv = 0, dis = 0;
    if (t->st[ST_MARK])
        adv = 1; /* 標記 */
    if (a->st[ST_HIDDEN])
        adv = 1; /* 從隱身攻擊 */
    if (t->st[ST_PRONE]) {
        if (kind == ATK_MELEE)
            adv = 1; /* 近戰打倒地的人 */
        else
            dis = 1; /* 射擊打倒地的人 */
    }
    if (kind == ATK_SHOOT) {
        if (tile_is_cover(g, t->x, t->y) || behind_wall(g, target))
            dis = 1; /* 掩體、盾牆 */
        int range = stats_of(a)->range;
        if (range > 0 && distance(a->x, a->y, t->x, t->y) * 2 > range)
            dis = 1; /* 超過射程一半 */
    }
    return adv - dis; /* 同時有優勢和劣勢就抵銷 */
}

int final_damage(const GameState *g, int attacker, int target, int rolled)
{
    int d = rolled;
    if (attacker >= 0 && g->units[attacker].st[ST_BUFF])
        d += 2; /* 號令 */
    if (faction_of(g, target) == FAC_KINGDOM && d > 1)
        d -= 1; /* 聖甲：受到的傷害 −1，最少 1 */
    return d;
}

/* 從 (ax,ay) 往 (bx,by) 的方向，取差距大的那一軸 */
static void dir_toward(int ax, int ay, int bx, int by, int *dx, int *dy)
{
    int ddx = bx - ax, ddy = by - ay;
    *dx = *dy = 0;
    if (abs(ddx) >= abs(ddy) && ddx != 0)
        *dx = ddx > 0 ? 1 : -1;
    else if (ddy != 0)
        *dy = ddy > 0 ? 1 : -1;
}

static void mark_tile(unsigned char mark[MAP_H][MAP_W], int x, int y, int *n)
{
    if (in_bounds(x, y) && !mark[y][x]) {
        mark[y][x] = 1;
        (*n)++;
    }
}

int skill_tiles(const GameState *g, int unit, int slot, int x, int y, unsigned char mark[MAP_H][MAP_W])
{
    memset(mark, 0, MAP_H * MAP_W);
    const Unit *u = &g->units[unit];
    const SkillInfo *sk = &SKILLS[unit_skill(u, slot)];
    int n = 0, dx, dy;
    switch (sk->area) {
    case AREA_ONE:
        mark_tile(mark, x, y, &n);
        break;
    case AREA_R1:
        for (int yy = y - 1; yy <= y + 1; yy++)
            for (int xx = x - 1; xx <= x + 1; xx++)
                mark_tile(mark, xx, yy, &n);
        break;
    case AREA_CROSS:
        mark_tile(mark, x, y, &n);
        mark_tile(mark, x + 1, y, &n);
        mark_tile(mark, x - 1, y, &n);
        mark_tile(mark, x, y + 1, &n);
        mark_tile(mark, x, y - 1, &n);
        break;
    case AREA_LINE:
        dir_toward(u->x, u->y, x, y, &dx, &dy);
        for (int k = 1; k <= sk->range; k++) {
            int xx = u->x + dx * k, yy = u->y + dy * k;
            if (!in_bounds(xx, yy))
                break;
            mark_tile(mark, xx, yy, &n);
            if (unit_skill(u, slot) == SK_RUSH && unit_at(g, xx, yy) >= 0)
                break; /* 蠻衝撞到第一個人就停 */
        }
        break;
    case AREA_CONE:
        dir_toward(u->x, u->y, x, y, &dx, &dy);
        for (int k = 1; k <= 2; k++) {
            int cx = u->x + dx * k, cy = u->y + dy * k;
            mark_tile(mark, cx, cy, &n);
            mark_tile(mark, cx + dy, cy + dx, &n); /* 往兩側各一格 */
            mark_tile(mark, cx - dy, cy - dx, &n);
        }
        break;
    case AREA_AROUND1:
        for (int yy = u->y - 1; yy <= u->y + 1; yy++)
            for (int xx = u->x - 1; xx <= u->x + 1; xx++)
                if (xx != u->x || yy != u->y)
                    mark_tile(mark, xx, yy, &n);
        break;
    case AREA_AROUND2:
        for (int yy = u->y - 2; yy <= u->y + 2; yy++)
            for (int xx = u->x - 2; xx <= u->x + 2; xx++)
                if (distance(xx, yy, u->x, u->y) <= 2)
                    mark_tile(mark, xx, yy, &n);
        break;
    }
    return n;
}

int skill_targets(const GameState *g, int unit, int slot, int x, int y, int out[NUM_UNITS])
{
    const Unit *u = &g->units[unit];
    const SkillInfo *sk = &SKILLS[unit_skill(u, slot)];
    unsigned char mark[MAP_H][MAP_W];
    skill_tiles(g, unit, slot, x, y, mark);
    int n = 0;
    for (int i = 0; i < NUM_UNITS; i++) {
        const Unit *v = &g->units[i];
        if (!unit_alive(v) || !mark[v->y][v->x])
            continue;
        int ally = v->owner_seat == u->owner_seat;
        if ((ally && (sk->affects & 2)) || (!ally && (sk->affects & 1)))
            out[n++] = i;
    }
    return n;
}

int reactions_leaving(const GameState *g, int unit, int x, int y, int out[NUM_UNITS])
{
    const Unit *u = &g->units[unit];
    int n = 0;
    for (int i = 0; i < NUM_UNITS; i++) {
        const Unit *e = &g->units[i];
        if (!unit_alive(e) || e->owner_seat == u->owner_seat || e->reacted || stats_of(e)->range > 0)
            continue; /* 只有近戰兵種會藉機攻擊，一回合一次 */
        if (distance(e->x, e->y, u->x, u->y) == 1 && distance(e->x, e->y, x, y) != 1)
            out[n++] = i;
    }
    return n;
}

int reactions_entering(const GameState *g, int unit, int fx, int fy, int out[NUM_UNITS])
{
    const Unit *u = &g->units[unit];
    int n = 0;
    if (!unit_alive(u))
        return 0;
    for (int i = 0; i < NUM_UNITS; i++) {
        const Unit *e = &g->units[i];
        if (!unit_alive(e) || e->owner_seat == u->owner_seat || !e->st[ST_GUARD])
            continue;
        if (distance(e->x, e->y, u->x, u->y) == 1 && distance(e->x, e->y, fx, fy) != 1)
            out[n++] = i;
    }
    return n;
}

void push_result(const GameState *g, int unit, int fx, int fy, int steps, int *ox, int *oy, int *hit, int *drown)
{
    const Unit *u = &g->units[unit];
    int dx, dy;
    dir_toward(fx, fy, u->x, u->y, &dx, &dy);
    if (dx == 0 && dy == 0)
        dx = u->owner_seat == 0 ? -1 : 1;
    if (faction_of(g, unit) == FAC_DWARF)
        steps--; /* 頑強 */
    int x = u->x, y = u->y;
    *hit = -1;
    *drown = 0;
    for (int s = 0; s < steps; s++) {
        int nx = x + dx, ny = y + dy, other;
        if (!in_bounds(nx, ny) || g->map.tiles[ny][nx] == TILE_MOUNTAIN) {
            *hit = -2; /* 牆 */
            break;
        }
        if ((other = unit_at(g, nx, ny)) >= 0 && other != unit) {
            *hit = other;
            break;
        }
        x = nx;
        y = ny;
        if (g->map.tiles[ny][nx] == TILE_RIVER) {
            *drown = 1;
            break;
        }
    }
    *ox = x;
    *oy = y;
}

/* ---- 驗證 ---- */

ErrCode validate_activate(const GameState *g, int seat, int unit)
{
    if (g->over || g->expect)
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

/* 所有動作共同的前提：輪到自己、這名隊員正在啟動、沒有還沒送完的事件 */
static ErrCode check_active(const GameState *g, int seat, int unit)
{
    if (g->over || g->expect)
        return E_BAD_STATE;
    if (g->turn_seat != seat)
        return E_NOT_YOUR_TURN;
    if (g->active_unit == -1 || g->active_unit != unit)
        return E_BAD_STATE;
    return OK;
}

/* 被嘲諷的話，只要嘲諷者是合法目標，就只能打他。reach 是這次攻擊或技能的格數（近戰 1） */
static ErrCode check_taunt(const GameState *g, int unit, int target, int reach)
{
    const Unit *u = &g->units[unit];
    int t = u->st[ST_TAUNT] - 1;
    if (t < 0 || t == target || !targetable(g, u->owner_seat, t))
        return OK;
    return distance(u->x, u->y, g->units[t].x, g->units[t].y) <= reach ? E_BAD_TARGET : OK;
}

ErrCode validate_move(const GameState *g, int seat, int unit, int x, int y)
{
    ErrCode e = check_active(g, seat, unit);
    if (e != OK)
        return e;
    const Unit *u = &g->units[unit];
    if (!in_bounds(x, y) || (u->x == x && u->y == y))
        return E_BAD_TARGET;
    if (g->move_left <= 0)
        return E_NO_AP;
    if (!tile_free(g, x, y))
        return E_BLOCKED;
    int c = move_cost(g, unit, x, y);
    if (c < 0)
        return E_BLOCKED;
    return c <= g->move_left ? OK : E_OUT_OF_RANGE;
}

static int can_shoot_at(const GameState *g, int unit, int t)
{
    const Unit *u = &g->units[unit];
    return targetable(g, u->owner_seat, t) && distance(u->x, u->y, g->units[t].x, g->units[t].y) <= stats_of(u)->range;
}

static int can_melee_at(const GameState *g, int unit, int t)
{
    const Unit *u = &g->units[unit];
    return targetable(g, u->owner_seat, t) && distance(u->x, u->y, g->units[t].x, g->units[t].y) == 1;
}

ErrCode validate_shoot(const GameState *g, int seat, int unit, int target)
{
    ErrCode e = check_active(g, seat, unit);
    if (e != OK)
        return e;
    if (g->acted || stats_of(&g->units[unit])->range <= 0)
        return E_BAD_STATE;
    if (!targetable(g, seat, target))
        return E_BAD_TARGET;
    if (!can_shoot_at(g, unit, target))
        return E_OUT_OF_RANGE;
    return check_taunt(g, unit, target, stats_of(&g->units[unit])->range);
}

ErrCode validate_melee(const GameState *g, int seat, int unit, int target)
{
    ErrCode e = check_active(g, seat, unit);
    if (e != OK)
        return e;
    if (g->acted || stats_of(&g->units[unit])->range > 0)
        return E_BAD_STATE;
    if (!targetable(g, seat, target))
        return E_BAD_TARGET;
    if (!can_melee_at(g, unit, target))
        return E_OUT_OF_RANGE;
    return check_taunt(g, unit, target, 1);
}

ErrCode validate_skill(const GameState *g, int seat, int unit, int slot, int x, int y)
{
    ErrCode e = check_active(g, seat, unit);
    if (e != OK)
        return e;
    const Unit *u = &g->units[unit];
    SkillId id = unit_skill(u, slot);
    if (id == SK_NONE || g->acted)
        return E_BAD_STATE;
    if (u->cd[slot] > 0)
        return E_ALREADY_DONE;
    const SkillInfo *sk = &SKILLS[id];
    if (!in_bounds(x, y))
        return E_BAD_TARGET;
    int d = distance(u->x, u->y, x, y);
    int t = unit_at(g, x, y);
    switch (sk->target) {
    case TGT_SELF:
        if (x != u->x || y != u->y)
            return E_BAD_TARGET;
        break;
    case TGT_ALLY:
        if (t < 0 || seat_of_unit(t) != seat || (id == SK_COMMAND && t == unit))
            return E_BAD_TARGET;
        if (d > sk->range)
            return E_OUT_OF_RANGE;
        if ((id == SK_HEAL || id == SK_ROT_HEAL) && g->units[t].hp >= stats_of(&g->units[t])->max_hp &&
            !g->units[t].st[ST_POISON] && !g->units[t].st[ST_BURN])
            return E_BAD_TARGET; /* 滿血又沒有中毒、著火 */
        break;
    case TGT_ENEMY:
        if (!targetable(g, seat, t))
            return E_BAD_TARGET;
        if (d > sk->range)
            return E_OUT_OF_RANGE;
        if (id == SK_BACKSTAB && !u->st[ST_HIDDEN])
            return E_BAD_STATE; /* 背刺要先隱身 */
        if ((e = check_taunt(g, unit, t, sk->range)) != OK)
            return e;
        break;
    case TGT_TILE:
        if (d > sk->range || (sk->area == AREA_CONE && d != 1))
            return E_OUT_OF_RANGE;
        if (id == SK_TUMBLE) {
            int c = move_cost(g, unit, x, y);
            if (!tile_free(g, x, y) || c < 0 || c > sk->range)
                return E_BLOCKED;
        }
        break;
    case TGT_LINE:
        if ((x != u->x && y != u->y) || d < 1 || d > sk->range)
            return E_BAD_TARGET;
        break;
    }
    return OK;
}

ErrCode validate_end(const GameState *g, int seat, int unit)
{
    return check_active(g, seat, unit);
}

/* ---- 套用事件 ---- */

static void hurt(Unit *u, int dmg)
{
    u->hp -= dmg;
}

static void heal(Unit *u, int amount)
{
    int max = UNIT_STATS[u->type].max_hp;
    u->hp = u->hp + amount > max ? max : u->hp + amount;
}

/* 一次啟動結束：持續幾次的狀態扣一次，嘲諷只管這一次 */
static void finish_activation(GameState *g)
{
    Unit *u = &g->units[g->active_unit];
    u->done = 1;
    static const Status ticking[] = {ST_BURN, ST_POISON, ST_SLOW, ST_ROOT};
    for (unsigned k = 0; k < sizeof(ticking) / sizeof(ticking[0]); k++)
        if (u->st[ticking[k]] > 0)
            u->st[ticking[k]]--;
    u->st[ST_TAUNT] = 0;
    g->active_unit = -1;
    g->move_left = 0;
    g->acted = 0;
    next_turn(g);
}

/* 沒有還沒送完的事件，而且啟動中的人倒下了，或做過動作又沒有移動力了：自動結束這次啟動 */
static void maybe_finish(GameState *g)
{
    if (g->active_unit < 0 || g->expect > 0)
        return;
    const Unit *u = &g->units[g->active_unit];
    if (!unit_alive(u) || (g->acted && g->move_left <= 0))
        finish_activation(g);
}

static void apply_effect(GameState *g, const Event *ev)
{
    Unit *t = &g->units[ev->target];
    switch ((EffectKind)ev->effect) {
    case EFF_HIT:
        if (ev->hit)
            hurt(t, ev->dmg);
        break;
    case EFF_DAMAGE:
        hurt(t, ev->amount);
        break;
    case EFF_HEAL:
        heal(t, ev->amount);
        t->st[ST_POISON] = 0;
        t->st[ST_BURN] = 0;
        break;
    case EFF_STATUS:
        if (ev->aux < 0 || ev->aux >= ST_COUNT)
            break;
        if (ev->aux == ST_RALLY && ev->amount && !t->st[ST_RALLY] && ev->target == g->active_unit)
            g->move_left += 2; /* 戰嚎對正在行動的人立刻生效 */
        t->st[ev->aux] = ev->amount;
        break;
    case EFF_MOVE:
        t->x = ev->x;
        t->y = ev->y;
        break;
    }
}

void apply_event(GameState *g, const Event *ev)
{
    switch (ev->type) {
    case EV_ACTIVATE: {
        Unit *u = &g->units[ev->unit];
        g->active_unit = ev->unit;
        g->acted = 0;
        g->move_left = move_budget(g, ev->unit);
        u->st[ST_WALL] = 0; /* 盾牆、守備只到自己下次啟動 */
        u->st[ST_GUARD] = 0;
        if (u->st[ST_PRONE]) {
            g->move_left /= 2; /* 起身花一半移動力 */
            u->st[ST_PRONE] = 0;
        }
        if (u->st[ST_ROOT])
            g->move_left = 0;
        if (u->st[ST_BURN])
            hurt(u, DOT_DAMAGE);
        if (u->st[ST_POISON])
            hurt(u, DOT_DAMAGE);
        maybe_finish(g); /* 被燒死、毒死的話直接結束 */
        break;
    }
    case EV_MOVE: {
        Unit *u = &g->units[ev->unit];
        int c = move_cost(g, ev->unit, ev->x, ev->y);
        int fx = u->x, fy = u->y;
        g->move_left -= c > 0 ? c : 0;
        u->x = ev->x;
        u->y = ev->y;
        int r[NUM_UNITS];
        g->expect = reactions_entering(g, ev->unit, fx, fy, r); /* 走進守備範圍：接著會有藉機攻擊 */
        maybe_finish(g);
        break;
    }
    case EV_REACT:
        g->expect = ev->amount + 1; /* 幾次藉機攻擊，加上之後的移動 */
        break;
    case EV_ATTACK: {
        Unit *a = &g->units[ev->unit];
        Unit *t = &g->units[ev->target];
        if (ev->hit) {
            hurt(t, ev->dmg);
            if (g->faction[a->owner_seat] == FAC_PLAGUE && unit_alive(t) && t->st[ST_POISON] < 2)
                t->st[ST_POISON] = 2; /* 感染 */
        }
        if (ev->unit == g->active_unit) { /* 自己的基本攻擊 */
            g->acted = 1;
            a->st[ST_HIDDEN] = 0;
            a->st[ST_BUFF] = 0;
        } else { /* 藉機攻擊 */
            a->reacted = 1;
            if (g->expect > 0)
                g->expect--;
            if (!unit_alive(t))
                g->expect = 0; /* 被打死就不會有後面的移動了 */
        }
        maybe_finish(g);
        break;
    }
    case EV_SKILL: {
        Unit *u = &g->units[ev->unit];
        int slot = ev->aux;
        g->acted = 1;
        if (slot >= 0 && slot < SKILL_SLOTS)
            u->cd[slot] = SKILLS[unit_skill(u, slot)].cooldown;
        u->st[ST_HIDDEN] = 0; /* 用技能就現身（潛行、翻滾會用效果再隱身） */
        u->st[ST_BUFF] = 0;
        g->expect = ev->amount;
        maybe_finish(g);
        break;
    }
    case EV_EFFECT:
        apply_effect(g, ev);
        if (g->expect > 0)
            g->expect--;
        maybe_finish(g);
        break;
    case EV_END_ACT:
        finish_activation(g);
        break;
    case EV_TIMEOUT:
        g->active_unit = ev->unit; /* 還沒選人時，等於這名隊員啟動後馬上結束 */
        g->expect = 0;
        finish_activation(g);
        break;
    case EV_ROUND:
        g->score[0] = ev->score0;
        g->score[1] = ev->score1;
        g->round = ev->round + 1;
        g->active_unit = -1;
        g->move_left = 0;
        g->acted = 0;
        g->expect = 0;
        for (int i = 0; i < NUM_UNITS; i++) {
            Unit *u = &g->units[i];
            u->done = 0;
            u->reacted = 0;
            u->st[ST_MARK] = 0;
            u->st[ST_BUFF] = 0;
            u->st[ST_RALLY] = 0;
            if (u->st[ST_HIDDEN] > 0)
                u->st[ST_HIDDEN]--;
            for (int k = 0; k < SKILL_SLOTS; k++)
                if (u->cd[k] > 0)
                    u->cd[k]--;
        }
        start_turn(g, 0);
        break;
    case EV_GAME_OVER:
        g->over = 1;
        g->winner_seat = ev->winner_seat;
        g->active_unit = -1;
        g->expect = 0;
        break;
    }
    /* 輪到的一方已經沒人能動、另一方還有（例如最後一個還沒動的人被打死）：換手，不然會卡住 */
    if (!g->over && g->active_unit == -1 && g->expect == 0 && !can_activate_any(g, g->turn_seat) &&
        can_activate_any(g, 1 - g->turn_seat))
        start_turn(g, 1 - g->turn_seat);
    g->last_seq = ev->seq;
}
