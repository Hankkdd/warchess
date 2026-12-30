/* 規則模組、協定、server 對局狀態機的單元測試，不需要網路。make test 執行。 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bot.h"
#include "game.h"
#include "match.h"
#include "protocol.h"

static int failures = 0;
static int checks = 0;

#define CHECK(cond)                                                                \
    do {                                                                           \
        checks++;                                                                  \
        if (!(cond)) {                                                             \
            fprintf(stderr, "%s:%d: CHECK 失敗：%s\n", __FILE__, __LINE__, #cond); \
            failures++;                                                            \
        }                                                                          \
    } while (0)

static Map test_map(void)
{
    Map m;
    if (map_load(&m, 1, "maps/map01.txt") != 0) {
        fprintf(stderr, "讀不到 maps/map01.txt，要在專案根目錄執行\n");
        exit(1);
    }
    return m;
}

/* 固定點數的骰子：每顆骰都擲出 *ctx（超過面數就取最大面） */
static int roll_fixed(void *ctx, int sides)
{
    int v = *(int *)ctx;
    return v > sides ? sides : v;
}

/* 依序擲出 v 裡的點數（用完就一直擲最後一個） */
typedef struct {
    int v[16], n, i;
} RollSeq;

static int roll_seq(void *ctx, int sides)
{
    RollSeq *r = ctx;
    int v = r->v[r->i < r->n ? r->i++ : r->n - 1];
    return v > sides ? sides : v;
}

static void place(GameState *g, int unit, int x, int y)
{
    g->units[unit].x = x;
    g->units[unit].y = y;
}

static void apply(GameState *g, Event e)
{
    apply_event(g, &e);
}

static void activate(GameState *g, int unit)
{
    apply(g, (Event){.type = EV_ACTIVATE, .unit = unit});
}

static void end_act(GameState *g, int unit)
{
    apply(g, (Event){.type = EV_END_ACT, .unit = unit});
}

static Cmd cmd(CmdType t, int unit, int a, int b)
{
    Cmd c = {.type = t, .unit = unit};
    if (t == CMD_MOVE) {
        c.x = a;
        c.y = b;
    } else {
        c.target = a;
    }
    return c;
}

static GameState setup(Faction f0, Faction f1)
{
    Map m = test_map();
    GameState g;
    game_init(&g, &m, f0, f1);
    return g;
}

/* ---- 規則 ----
 * 地圖 maps/map01.txt（13 x 9）：
 *   y0 .............
 *   y1 0.ff..*.f..m1     據點：(6,1)、(3,4)、(9,4)、(6,7)
 *   y2 0.f....mf...1     席位 0 的出生點（靠中線的先）：(1,4)、(0,4)、(0,3)、(0,5)、(0,2)、(0,6)、(0,1)、(0,7)
 *   y3 0...m.~.f...1     席位 1 是對稱點：(11,4)、(12,4)、(12,5)、(12,3)、…
 *   y4 00.*m.~.m*.11
 *   y5 0...f.~.m...1     王國（席位 0）：0 劍士、1 長弓手、2 牧師、3 遊俠
 *   y6 0...fm....f.1
 *   y7 0m..f.*..ff.1
 *   y8 .............
 */

static void test_map_and_init(void)
{
    Map m = test_map();
    CHECK(m.obj_n == 4);
    CHECK(m.obj_x[1] == 3 && m.obj_y[1] == 4);
    CHECK(m.tiles[4][6] == TILE_RIVER && m.tiles[1][2] == TILE_FOREST && m.tiles[3][4] == TILE_MOUNTAIN);
    CHECK(m.spawn_x[0][0] == 1 && m.spawn_y[0][0] == 4);
    CHECK(m.spawn_x[0][2] == 0 && m.spawn_y[0][2] == 3);
    CHECK(m.spawn_x[1][0] == 11 && m.spawn_y[1][0] == 4); /* 對稱點 */
    Map bad;
    CHECK(map_load(&bad, 9, "maps/no_such_map.txt") != 0);

    GameState g = setup(FAC_KINGDOM, FAC_GREENSKIN);
    CHECK(g.units[0].type == U_SWORDSMAN && g.units[0].x == 1 && g.units[0].y == 4);
    CHECK(g.units[3].present && !g.units[4].present); /* 王國 4 人，後面是空位 */
    CHECK(!unit_alive(&g.units[4]));
    CHECK(g.units[8].type == U_GS_WARBOSS && g.units[15].present); /* 綠皮 8 人 */
    CHECK(seat_of_unit(8) == 1);
    CHECK(faction_from_name("PLAGUE") == FAC_PLAGUE && faction_from_name("x") == -1);
    CHECK(strcmp(unit_glyph(U_DW_SHIELD), "盾") == 0);
    CHECK(unit_skill(&g.units[0], 0) == SK_SHIELD_BASH && unit_skill(&g.units[0], 1) == SK_TAUNT);
    CHECK(strcmp(SKILLS[SK_TUMBLE].label, "翻滾") == 0 && strcmp(status_label(ST_PRONE), "倒地") == 0);

    /* 陣容裡的兵種都有兩個技能；每個陣營全滅的擊殺分都是 8 */
    for (int f = 0; f < FACTION_COUNT; f++) {
        int total = 0;
        for (int i = 0; i < FACTIONS[f].count; i++) {
            UnitType t = FACTIONS[f].roster[i];
            CHECK(UNIT_STATS[t].skills[0] != SK_NONE && UNIT_STATS[t].skills[1] != SK_NONE);
            total += KILL_VALUE[t];
        }
        CHECK(total == 8);
    }
}

static void test_move(void)
{
    GameState g = setup(FAC_KINGDOM, FAC_DWARF);
    CHECK(move_cost(&g, 0, 3, 4) == 2);
    CHECK(move_cost(&g, 0, 6, 4) == -1); /* 河流 */
    activate(&g, 0);
    CHECK(g.move_left == 3 && !g.acted);
    CHECK(validate_move(&g, 0, 0, 3, 4) == OK);
    CHECK(validate_move(&g, 0, 0, 4, 4) == E_OUT_OF_RANGE); /* 山地花 3，總共 5 */
    CHECK(validate_move(&g, 0, 0, 0, 4) == E_BLOCKED);
    CHECK(validate_move(&g, 1, 8, 10, 4) == E_NOT_YOUR_TURN);
}

static void test_action_economy(void)
{
    /* 移動可以拆成動作前後兩段；一次啟動只有一個動作；移動和動作都用完就自動結束 */
    GameState g = setup(FAC_KINGDOM, FAC_DWARF);
    place(&g, 0, 5, 0);
    place(&g, 8, 3, 0); /* 盾衛 */
    activate(&g, 0);
    CHECK(validate_melee(&g, 0, 0, 8) == E_OUT_OF_RANGE);
    apply(&g, (Event){.type = EV_MOVE, .unit = 0, .x = 4, .y = 0});
    CHECK(g.move_left == 2);
    CHECK(validate_melee(&g, 0, 0, 8) == OK);
    CHECK(validate_shoot(&g, 0, 0, 8) == E_BAD_STATE); /* 劍士不能射擊 */
    apply(&g, (Event){.type = EV_ATTACK, .unit = 0, .target = 8, .kind = ATK_MELEE});
    CHECK(g.acted && g.active_unit == 0);
    CHECK(validate_melee(&g, 0, 0, 8) == E_BAD_STATE);
    CHECK(validate_skill(&g, 0, 0, 1, 4, 0) == E_BAD_STATE); /* 動作用掉了，技能也不行 */
    CHECK(validate_move(&g, 0, 0, 6, 0) == OK);              /* 還能走剩下的 2 */
    apply(&g, (Event){.type = EV_MOVE, .unit = 0, .x = 6, .y = 0});
    CHECK(g.move_left == 0 && g.active_unit == -1 && g.units[0].done); /* 自動結束 */

    /* 長弓手只能射擊；射擊之後還能走 */
    place(&g, 1, 5, 2);
    place(&g, 11, 8, 2); /* 火銃手 */
    g.turn_seat = 0;
    g.quota = 1;
    activate(&g, 1);
    CHECK(validate_melee(&g, 0, 1, 11) == E_BAD_STATE);
    CHECK(validate_shoot(&g, 0, 1, 11) == OK);
    apply(&g, (Event){.type = EV_ATTACK, .unit = 1, .target = 11, .kind = ATK_SHOOT});
    CHECK(g.active_unit == 1 && g.move_left == 3);
    end_act(&g, 1);
    CHECK(g.units[1].done && g.active_unit == -1);
}

static void test_attack_modifiers(void)
{
    /* 掩體：射擊站在森林、山地的目標劣勢；近戰不受影響 */
    GameState g = setup(FAC_KINGDOM, FAC_DWARF);
    place(&g, 1, 6, 2);
    place(&g, 11, 8, 3); /* 火銃手站森林，距離 3（剛好一半，不算遠） */
    CHECK(tile_is_cover(&g, 8, 3));
    CHECK(attack_mode(&g, 1, 11, ATK_SHOOT) == -1);
    g.units[11].st[ST_MARK] = 1;
    CHECK(attack_mode(&g, 1, 11, ATK_SHOOT) == 0); /* 標記抵銷 */
    CHECK(attack_mode(&g, 1, 11, ATK_MELEE) == 1);  /* 近戰沒有掩體劣勢，只剩標記的優勢 */
    g.units[11].st[ST_MARK] = 0;

    /* 倒地：近戰優勢、射擊劣勢 */
    place(&g, 11, 8, 2);
    g.units[11].st[ST_PRONE] = 1;
    CHECK(attack_mode(&g, 1, 11, ATK_SHOOT) == -1 && attack_mode(&g, 0, 11, ATK_MELEE) == 1);
    g.units[11].st[ST_PRONE] = 0;

    /* 隱身：不能被選為目標，從隱身攻擊有優勢 */
    g.units[3].st[ST_HIDDEN] = 2;
    CHECK(!targetable(&g, 1, 3) && targetable(&g, 1, 0));
    CHECK(attack_mode(&g, 3, 11, ATK_MELEE) == 1);
    g.units[3].st[ST_HIDDEN] = 0;

    /* 盾牆：AC +3，相鄰隊友被射擊時射擊方劣勢 */
    place(&g, 8, 9, 2);
    int ac = effective_ac(&g, 8);
    g.units[8].st[ST_WALL] = 1;
    CHECK(effective_ac(&g, 8) == ac + 3);
    CHECK(attack_mode(&g, 1, 11, ATK_SHOOT) == -1);

    /* 號令 +2、戰嚎 +1、中毒 −2 */
    int base = attack_bonus(&g, 0, 8, ATK_MELEE);
    g.units[0].st[ST_BUFF] = 1;
    CHECK(attack_bonus(&g, 0, 8, ATK_MELEE) == base + 2);
    g.units[0].st[ST_RALLY] = 1;
    CHECK(attack_bonus(&g, 0, 8, ATK_MELEE) == base + 3);
    g.units[0].st[ST_POISON] = 2;
    CHECK(attack_bonus(&g, 0, 8, ATK_MELEE) == base + 1);
}

static void test_damage_rules(void)
{
    GameState p = setup(FAC_PLAGUE, FAC_KINGDOM);
    CHECK(final_damage(&p, 2, 8, 4) == 3);  /* 目標是王國：聖甲 −1 */
    CHECK(final_damage(&p, 2, 8, 1) == 1);  /* 聖甲最少留 1 */
    CHECK(final_damage(&p, 8, 2, 4) == 4);  /* 打腐沼沒有減免 */
    p.units[2].st[ST_BUFF] = 1;
    CHECK(final_damage(&p, 2, 8, 4) == 5);  /* 號令 +2、聖甲 −1 */
    CHECK(final_damage(&p, -1, 8, 4) == 3); /* 範圍傷害沒有攻擊者，聖甲照樣減 */

    /* 腐沼的基本攻擊命中就中毒 */
    place(&p, 4, 6, 0); /* 毒箭手 */
    place(&p, 9, 9, 0);
    activate(&p, 4);
    apply(&p, (Event){.type = EV_ATTACK, .unit = 4, .target = 9, .kind = ATK_SHOOT, .hit = 1, .dmg = 2});
    CHECK(p.units[9].st[ST_POISON] == 2 && p.units[9].hp == UNIT_STATS[U_LONGBOW].max_hp - 2);
}

static void test_statuses(void)
{
    GameState g = setup(FAC_KINGDOM, FAC_DWARF);
    int hp = g.units[0].hp;
    g.units[0].st[ST_BURN] = 2;
    g.units[0].st[ST_POISON] = 1;
    activate(&g, 0);
    CHECK(g.units[0].hp == hp - 2 * DOT_DAMAGE); /* 著火、中毒各扣一次 */
    end_act(&g, 0);
    CHECK(g.units[0].st[ST_BURN] == 1 && g.units[0].st[ST_POISON] == 0);

    /* 倒地：起身花一半移動力 */
    g = setup(FAC_KINGDOM, FAC_DWARF);
    g.units[3].st[ST_PRONE] = 1; /* 遊俠移動 4 */
    activate(&g, 3);
    CHECK(g.move_left == 2 && !g.units[3].st[ST_PRONE]);

    /* 定身：不能移動；減速：−2 */
    g = setup(FAC_KINGDOM, FAC_DWARF);
    g.units[3].st[ST_ROOT] = 1;
    activate(&g, 3);
    CHECK(g.move_left == 0 && g.active_unit == 3); /* 還能做動作，不會自動結束 */
    end_act(&g, 3);
    CHECK(!g.units[3].st[ST_ROOT]);
    g = setup(FAC_KINGDOM, FAC_DWARF);
    g.units[3].st[ST_SLOW] = 2;
    activate(&g, 3);
    CHECK(g.move_left == 2);

    /* 被燒死就直接結束啟動 */
    g = setup(FAC_KINGDOM, FAC_DWARF);
    g.units[1].hp = 2;
    g.units[1].st[ST_BURN] = 1;
    activate(&g, 1);
    CHECK(!unit_alive(&g.units[1]) && g.active_unit == -1);

    /* 回合結束：標記、號令、戰嚎消失；隱身、冷卻減 1 */
    g = setup(FAC_KINGDOM, FAC_DWARF);
    g.units[0].st[ST_MARK] = 1;
    g.units[0].st[ST_BUFF] = 1;
    g.units[0].st[ST_RALLY] = 1;
    g.units[0].st[ST_HIDDEN] = 2;
    g.units[0].cd[0] = 2;
    apply(&g, (Event){.type = EV_ROUND, .round = 1});
    CHECK(!g.units[0].st[ST_MARK] && !g.units[0].st[ST_BUFF] && !g.units[0].st[ST_RALLY]);
    CHECK(g.units[0].st[ST_HIDDEN] == 1 && g.units[0].cd[0] == 1);

    /* 嘲諷：被嘲諷的人打得到嘲諷者時，只能打他 */
    g = setup(FAC_KINGDOM, FAC_DWARF);
    g.turn_seat = 1;
    place(&g, 8, 5, 0);  /* 盾衛 */
    place(&g, 0, 4, 0);  /* 劍士 */
    place(&g, 3, 6, 0);  /* 遊俠 */
    g.units[8].st[ST_TAUNT] = 0 + 1;
    activate(&g, 8);
    CHECK(validate_melee(&g, 1, 8, 3) == E_BAD_TARGET);
    CHECK(validate_melee(&g, 1, 8, 0) == OK);
}

static void test_turn_order(void)
{
    /* 王國 4 人 vs 綠皮 8 人：每一輪可以連動「我方剩下人數 ÷ 對方剩下人數」名（無條件進位） */
    GameState g = setup(FAC_KINGDOM, FAC_GREENSKIN);
    int order[12], n = 0;
    while (!game_round_over(&g) && n < 12) {
        int seat = g.turn_seat, quota = g.quota;
        CHECK(quota >= 1);
        for (int q = 0; q < quota; q++) {
            int u = -1;
            for (int i = seat * UNITS_PER_SEAT; i < (seat + 1) * UNITS_PER_SEAT && u < 0; i++)
                if (validate_activate(&g, seat, i) == OK)
                    u = i;
            CHECK(u >= 0 && g.turn_seat == seat);
            activate(&g, u);
            end_act(&g, u);
            order[n++] = seat;
        }
    }
    static const int want[12] = {0, 1, 1, 1, 0, 1, 1, 1, 0, 1, 1, 0};
    CHECK(n == 12 && memcmp(order, want, sizeof(want)) == 0);
    apply(&g, (Event){.type = EV_ROUND, .round = 1});
    CHECK(!g.units[0].done && g.turn_seat == 0 && g.round == 2 && g.quota == 1);
}

static void test_skill_validate(void)
{
    GameState g = setup(FAC_KINGDOM, FAC_DWARF);
    place(&g, 0, 5, 0);
    place(&g, 11, 6, 0); /* 火銃手 */
    place(&g, 2, 5, 2);  /* 牧師 */
    place(&g, 1, 7, 2);  /* 長弓手 */
    activate(&g, 0);
    CHECK(validate_skill(&g, 0, 0, 0, 6, 0) == OK);           /* 盾擊相鄰敵人 */
    CHECK(validate_skill(&g, 0, 0, 0, 5, 2) == E_BAD_TARGET); /* 打隊友不行 */
    CHECK(validate_skill(&g, 0, 0, 1, 5, 0) == OK);           /* 嘲諷：對自己 */
    CHECK(validate_skill(&g, 0, 0, 1, 6, 0) == E_BAD_TARGET);
    g.units[0].cd[0] = 1;
    CHECK(validate_skill(&g, 0, 0, 0, 6, 0) == E_ALREADY_DONE); /* 冷卻中 */
    end_act(&g, 0);

    g.turn_seat = 0;
    g.quota = 1;
    activate(&g, 2);
    CHECK(validate_skill(&g, 0, 2, 0, 7, 2) == E_BAD_TARGET); /* 滿血不能治療 */
    g.units[1].st[ST_BURN] = 1;
    CHECK(validate_skill(&g, 0, 2, 0, 7, 2) == OK);           /* 滿血但著火可以 */
    g.units[1].st[ST_BURN] = 0;
    g.units[1].hp = 5;
    CHECK(validate_skill(&g, 0, 2, 0, 7, 2) == OK);
    place(&g, 1, 9, 2);
    CHECK(validate_skill(&g, 0, 2, 0, 9, 2) == E_OUT_OF_RANGE); /* 4 格 */
    CHECK(validate_skill(&g, 0, 2, 1, 6, 0) == OK);             /* 聖光：5 格內一格 */
    CHECK(validate_skill(&g, 0, 2, 1, 11, 2) == E_OUT_OF_RANGE);

    /* 範圍：聖光是十字，敵我都算 */
    int list[NUM_UNITS];
    place(&g, 0, 6, 1);
    int n = skill_targets(&g, 2, 1, 6, 0, list);
    CHECK(n == 2);
    unsigned char mark[MAP_H][MAP_W] = {0};
    CHECK(skill_tiles(&g, 2, 1, 6, 1, mark) == 5 && mark[0][6] && mark[1][5] && !mark[0][5]);

    /* 翻滾要走得到的空格；背刺要先隱身；散彈要指相鄰格 */
    GameState k = setup(FAC_KINGDOM, FAC_PLAGUE);
    place(&k, 3, 5, 0);
    place(&k, 8, 6, 0);
    activate(&k, 3);
    CHECK(validate_skill(&k, 0, 3, 1, 2, 0) == OK);
    CHECK(validate_skill(&k, 0, 3, 1, 6, 0) == E_BLOCKED);
    CHECK(validate_skill(&k, 0, 3, 1, 1, 0) == E_OUT_OF_RANGE);
    GameState p = setup(FAC_PLAGUE, FAC_DWARF);
    CHECK(p.units[2].type == U_PL_ASSASSIN);
    place(&p, 2, 5, 0);
    place(&p, 8, 6, 0);
    activate(&p, 2);
    CHECK(validate_skill(&p, 0, 2, 1, 6, 0) == E_BAD_STATE);
    p.units[2].st[ST_HIDDEN] = 1;
    CHECK(validate_skill(&p, 0, 2, 1, 6, 0) == OK);
    GameState d = setup(FAC_DWARF, FAC_KINGDOM);
    CHECK(d.units[3].type == U_DW_GUNNER);
    place(&d, 3, 5, 0);
    activate(&d, 3);
    CHECK(validate_skill(&d, 0, 3, 1, 6, 0) == OK);
    CHECK(validate_skill(&d, 0, 3, 1, 7, 0) == E_OUT_OF_RANGE);
}

/* ---- 協定 ---- */

static void test_linebuf(void)
{
    LineBuf lb;
    char line[PROTO_MAX_LINE];
    linebuf_init(&lb);
    linebuf_push(&lb, "HELLO Al", 8);
    CHECK(linebuf_pop(&lb, line, sizeof(line)) == 0);
    linebuf_push(&lb, "ice\nREADY\r\n", 11);
    CHECK(linebuf_pop(&lb, line, sizeof(line)) == 1 && strcmp(line, "HELLO Alice") == 0);
    CHECK(linebuf_pop(&lb, line, sizeof(line)) == 1 && strcmp(line, "READY") == 0);
    CHECK(linebuf_pop(&lb, line, sizeof(line)) == 0);
    char big[PROTO_MAX_LINE + 100];
    memset(big, 'x', sizeof(big));
    linebuf_push(&lb, big, sizeof(big));
    CHECK(linebuf_pop(&lb, line, sizeof(line)) == -1);
}

static void test_parse_cmd(void)
{
    Cmd c;
    CHECK(parse_cmd("HELLO Alice", &c) == OK && c.type == CMD_HELLO && strcmp(c.name, "Alice") == 0);
    CHECK(parse_cmd("MOVE 1 2 3", &c) == OK && c.x == 2 && c.y == 3);
    CHECK(parse_cmd("SKILL 4 1 6 2", &c) == OK && c.type == CMD_SKILL && c.slot == 1 && c.x == 6 && c.y == 2);
    CHECK(parse_cmd("SKILL 4 -1", &c) == E_PARSE);
    CHECK(parse_cmd("PICK_FACTION DWARF", &c) == OK && c.faction == FAC_DWARF);
    CHECK(parse_cmd("PICK_FACTION ELVES", &c) == E_PARSE);
    CHECK(parse_cmd("PASS", &c) == E_PARSE); /* 第三版沒有放棄反擊 */
    CHECK(parse_cmd("", &c) == E_PARSE);
    CHECK(parse_cmd("MOVE 1 2", &c) == E_PARSE);
    CHECK(parse_cmd("HELLO bad-name", &c) == E_PARSE);
    CHECK(parse_cmd("RECONNECT 7 zz", &c) == E_PARSE);

    Cmd all[] = {
        {.type = CMD_HELLO, .name = "Bob"}, {.type = CMD_RECONNECT, .player_id = 7, .token = "00ff12ab"},
        {.type = CMD_CREATE_ROOM}, {.type = CMD_CREATE_AI_ROOM}, {.type = CMD_JOIN_ROOM, .room_id = 7},
        {.type = CMD_READY}, cmd(CMD_ACTIVATE, 3, 0, 0), cmd(CMD_MOVE, 3, 4, 5), cmd(CMD_SHOOT, 3, 9, 0),
        cmd(CMD_MELEE, 3, 9, 0), {.type = CMD_SKILL, .unit = 4, .slot = 1, .x = 6, .y = 2},
        cmd(CMD_END_ACTIVATION, 3, 0, 0), {.type = CMD_PICK_FACTION, .faction = FAC_PLAGUE},
        {.type = CMD_PICK_MODE, .mode = MODE_WIPE}, {.type = CMD_LIST_ROOMS},
        {.type = CMD_SYNC}, {.type = CMD_LEAVE}, {.type = CMD_PING},
    };
    for (size_t i = 0; i < sizeof(all) / sizeof(all[0]); i++) {
        char buf[PROTO_MAX_LINE];
        int n = fmt_cmd(buf, sizeof(buf), &all[i]);
        CHECK(n > 0 && buf[n - 1] == '\n');
        buf[n - 1] = '\0';
        Cmd back;
        CHECK(parse_cmd(buf, &back) == OK);
        CHECK(memcmp(&back, &all[i], sizeof(Cmd)) == 0);
    }
}

static void test_srv_roundtrip(void)
{
    Event evs[] = {
        {.type = EV_ACTIVATE, .seq = 1, .unit = 2},
        {.type = EV_MOVE, .seq = 2, .unit = 2, .x = 3, .y = 4},
        {.type = EV_ATTACK, .seq = 3, .unit = 9, .target = 5, .kind = ATK_MELEE, .roll = 4, .roll2 = 3, .need = 11,
         .hit = 1, .dmg = 7},
        {.type = EV_ATTACK, .seq = 3, .unit = 9, .target = 5, .kind = ATK_SHOOT, .roll = 1, .need = 11},
        {.type = EV_REACT, .seq = 3, .unit = 2, .x = 5, .y = 6, .amount = 2},
        {.type = EV_SKILL, .seq = 3, .unit = 5, .aux = 1, .x = 9, .y = 2, .amount = 4},
        {.type = EV_EFFECT, .seq = 4, .target = 9, .effect = EFF_HIT, .amount = 6, .roll = 15, .roll2 = 7, .need = 9,
         .hit = 1, .dmg = 6},
        {.type = EV_EFFECT, .seq = 4, .target = 9, .effect = EFF_HIT, .roll = 2, .need = 9},
        {.type = EV_EFFECT, .seq = 4, .target = 9, .effect = EFF_STATUS, .aux = ST_BURN, .amount = 2},
        {.type = EV_EFFECT, .seq = 4, .target = 9, .effect = EFF_MOVE, .x = 7, .y = 1},
        {.type = EV_END_ACT, .seq = 4, .unit = 6},
        {.type = EV_TIMEOUT, .seq = 4, .unit = 5},
        {.type = EV_ROUND, .seq = 5, .round = 1, .score0 = 2},
        {.type = EV_GAME_OVER, .seq = 6, .winner_seat = -1, .reason = OVER_ROUNDS},
    };
    for (size_t i = 0; i < sizeof(evs) / sizeof(evs[0]); i++) {
        char buf[PROTO_MAX_LINE];
        int n = fmt_event(buf, sizeof(buf), &evs[i]);
        CHECK(n > 0);
        buf[n - 1] = '\0';
        SrvMsg m;
        CHECK(parse_srv(buf, &m) == OK && m.type == SM_EVENT);
        CHECK(memcmp(&m.ev, &evs[i], sizeof(Event)) == 0);
    }
    SrvMsg m;
    CHECK(parse_srv("WELCOME 3 a1b2c3d4", &m) == OK && m.player_id == 3);
    CHECK(parse_srv("FACTION 1 GREENSKIN", &m) == OK && m.type == SM_FACTION && m.seat == 1 &&
          m.faction == FAC_GREENSKIN);
    CHECK(parse_srv("TIMER 45 12", &m) == OK && m.limit == 45);
    CHECK(parse_srv("EV_MOVE 1 2", &m) == E_PARSE);
    CHECK(parse_srv("ROOMS 2 3 hank 7 bro", &m) == OK && m.type == SM_ROOMS && m.room_n == 2 &&
          m.room_ids[1] == 7 && strcmp(m.room_host[0], "hank") == 0);
    CHECK(parse_srv("ROOMS 0", &m) == OK && m.room_n == 0);
    CHECK(parse_srv("ROOMS 2 3 hank", &m) == E_PARSE);
    char rb[128];
    parse_srv("ROOMS 1 3 hank", &m);
    fmt_srv(rb, sizeof(rb), &m);
    CHECK(strcmp(rb, "ROOMS 1 3 hank\n") == 0);
    Cmd lc;
    CHECK(parse_cmd("LIST_ROOMS", &lc) == OK && lc.type == CMD_LIST_ROOMS);
}

static void test_snapshot_roundtrip(void)
{
    GameState g = setup(FAC_GREENSKIN, FAC_PLAGUE); /* 8 + 6 名，最長的快照 */
    g.last_seq = 17;
    g.round = 2;
    g.turn_seat = 1;
    g.active_unit = 9;
    g.move_left = 2;
    g.acted = 1;
    g.quota = 2;
    g.mode = MODE_WIPE;
    g.score[0] = 1;
    g.units[1].hp = -2;
    g.units[10].st[ST_POISON] = 3;
    g.units[10].st[ST_TAUNT] = 12;
    g.units[3].cd[1] = 99;
    g.units[3].reacted = 1;

    char buf[PROTO_MAX_LINE];
    int n = fmt_snapshot(buf, sizeof(buf), &g);
    CHECK(n > 0 && n < PROTO_MAX_LINE);
    buf[n - 1] = '\0';
    SrvMsg m;
    CHECK(parse_srv(buf, &m) == OK && m.type == SM_SNAPSHOT);
    m.snap.map = g.map;
    char again[PROTO_MAX_LINE];
    fmt_snapshot(again, sizeof(again), &m.snap);
    again[n - 1] = '\0';
    CHECK(strcmp(buf, again) == 0);
    CHECK(m.snap.faction[0] == FAC_GREENSKIN && m.snap.acted == 1 && m.snap.mode == MODE_WIPE);
    CHECK(m.snap.units[10].st[ST_TAUNT] == 12 && m.snap.units[3].cd[1] == 99);
    CHECK(!m.snap.units[14].present && m.snap.units[14].owner_seat == 1);
}

static void test_kill_points(void)
{
    GameState g = setup(FAC_KINGDOM, FAC_GREENSKIN);
    CHECK(kill_points(&g, 0) == 0 && kill_points(&g, 1) == 0);
    g.score[0] = 3;
    g.units[8].hp = 0;   /* 戰酋：控制值 2 */
    g.units[9].hp = -3;  /* 斧手：1 */
    g.units[12].hp = 0;  /* 自爆哥布林：0 */
    g.units[1].hp = 0;   /* 王國的長弓手：2，算給席位 1 */
    CHECK(kill_points(&g, 0) == 3);
    CHECK(kill_points(&g, 1) == 2);
    CHECK(total_score(&g, 0) == 6 && total_score(&g, 1) == 2);
    /* 快照帶著陣亡的隊員，重新同步後擊殺分不會不見 */
    char buf[PROTO_MAX_LINE];
    int n = fmt_snapshot(buf, sizeof(buf), &g);
    buf[n - 1] = '\0';
    SrvMsg m;
    CHECK(parse_srv(buf, &m) == OK);
    m.snap.map = g.map;
    CHECK(total_score(&m.snap, 0) == 6 && total_score(&m.snap, 1) == 2);
}

/* ---- server 對局狀態機 ---- */

static void test_match_basics(void)
{
    Map map = test_map();
    int six = 6;
    Match m;
    EventList out;
    match_start(&m, &map, FAC_KINGDOM, FAC_DWARF, roll_fixed, &six);
    Match before = m;
    Cmd c = cmd(CMD_MOVE, 8, 10, 4);
    CHECK(match_command(&m, 1, &c, &out) == E_NOT_YOUR_TURN);
    CHECK(out.n == 0 && memcmp(&before, &m, sizeof(Match)) == 0);
    c = cmd(CMD_ACTIVATE, 0, 0, 0);
    CHECK(match_command(&m, 0, &c, &out) == OK && out.ev[0].type == EV_ACTIVATE && out.ev[0].seq == 1);

    int twenty = 20; /* 全滅 */
    match_start(&m, &map, FAC_KINGDOM, FAC_KINGDOM, roll_fixed, &twenty);
    for (int u = 8; u < 12; u++)
        m.g.units[u].hp = 0;
    m.g.units[8].hp = 1;
    place(&m.g, 8, 3, 4);
    c = cmd(CMD_ACTIVATE, 1, 0, 0);
    match_command(&m, 0, &c, &out);
    c = cmd(CMD_SHOOT, 1, 8, 0);
    CHECK(match_command(&m, 0, &c, &out) == OK);
    CHECK(out.n == 2 && out.ev[1].type == EV_GAME_OVER && out.ev[1].winner_seat == 0);

    /* 一路逾時到回合結束：王國 4 人、矮人 5 人（沒有反擊，所以不會有放棄） */
    match_start(&m, &map, FAC_KINGDOM, FAC_DWARF, roll_fixed, &six);
    int rounds = 0;
    for (int i = 0; i < 20 && m.g.round == 1; i++) {
        match_timeout(&m, &out);
        for (int k = 0; k < out.n; k++) {
            rounds += out.ev[k].type == EV_ROUND;
        }
    }
    CHECK(rounds == 1);
}

static void test_gang_up(void)
{
    /* 綠皮圍毆：目標身邊每多一名其他綠皮，命中 +1，最多 +2 */
    GameState g = setup(FAC_GREENSKIN, FAC_KINGDOM);
    CHECK(g.units[1].type == U_GS_AXE && g.units[2].type == U_GS_AXE && g.units[6].type == U_GS_AXE);
    place(&g, 1, 5, 2);
    place(&g, 8, 6, 2);
    int base = attack_bonus(&g, 1, 8, ATK_MELEE);
    CHECK(base == UNIT_STATS[U_GS_AXE].atk);
    place(&g, 2, 7, 2);
    CHECK(attack_bonus(&g, 1, 8, ATK_MELEE) == base + 1);
    place(&g, 6, 6, 3);
    place(&g, 0, 6, 1);
    CHECK(attack_bonus(&g, 1, 8, ATK_MELEE) == base + 2); /* 三名也只 +2 */
    CHECK(hit_need(&g, 1, 8, ATK_MELEE) == UNIT_STATS[U_SWORDSMAN].ac - base - 2);
}

static void test_d20_attack(void)
{
    Map map = test_map();
    Match m;
    EventList out;
    /* 長弓手射擊相鄰的盾衛：AC 18 − 攻擊 +6 → 要擲 12；擲 12 命中、傷害 1d8+2 擲 5 → 7，盾衛沒有減傷 */
    RollSeq rs = {{12, 5}, 2, 0};
    match_start(&m, &map, FAC_KINGDOM, FAC_DWARF, roll_seq, &rs);
    CHECK(m.g.units[8].type == U_DW_SHIELD);
    place(&m.g, 1, 5, 2);
    place(&m.g, 8, 6, 2);
    Cmd c = cmd(CMD_ACTIVATE, 1, 0, 0);
    match_command(&m, 0, &c, &out);
    c = cmd(CMD_SHOOT, 1, 8, 0);
    CHECK(match_command(&m, 0, &c, &out) == OK);
    CHECK(out.ev[0].need == 12 && out.ev[0].hit && out.ev[0].dmg == 7);

    /* 擲 1 一定沒中 */
    RollSeq miss = {{1}, 1, 0};
    match_start(&m, &map, FAC_KINGDOM, FAC_DWARF, roll_seq, &miss);
    place(&m.g, 0, 5, 2);
    place(&m.g, 8, 6, 2);
    m.g.units[0].st[ST_BUFF] = 1; /* 加值再高也一樣 */
    c = cmd(CMD_ACTIVATE, 0, 0, 0);
    match_command(&m, 0, &c, &out);
    c = cmd(CMD_MELEE, 0, 8, 0);
    CHECK(match_command(&m, 0, &c, &out) == OK && !out.ev[0].hit);

    /* 擲 20 一定命中而且爆擊：傷害骰擲兩次，加值只算一次。劍士 1d8+3：擲 4、6 → 4+3+6 = 13 */
    RollSeq crit = {{20, 4, 6}, 3, 0};
    match_start(&m, &map, FAC_KINGDOM, FAC_DWARF, roll_seq, &crit);
    place(&m.g, 0, 5, 2);
    place(&m.g, 8, 6, 2);
    c = cmd(CMD_ACTIVATE, 0, 0, 0);
    match_command(&m, 0, &c, &out);
    c = cmd(CMD_MELEE, 0, 8, 0);
    CHECK(match_command(&m, 0, &c, &out) == OK && out.ev[0].hit && out.ev[0].dmg == 13);

    /* 遠距離（超過射程一半）劣勢：擲兩顆取低 */
    GameState g = setup(FAC_KINGDOM, FAC_DWARF);
    place(&g, 1, 1, 2);
    place(&g, 8, 4, 2); /* 距離 3：剛好一半，不算 */
    activate(&g, 1);
    CHECK(attack_mode(&g, 1, 8, ATK_SHOOT) == 0);
    place(&g, 8, 5, 2); /* 距離 4 */
    CHECK(attack_mode(&g, 1, 8, ATK_SHOOT) == -1);
    g.units[8].st[ST_MARK] = 1; /* 標記抵銷 */
    CHECK(attack_mode(&g, 1, 8, ATK_SHOOT) == 0);
}

static void test_decapitation(void)
{
    Map map = test_map();
    Match m;
    EventList out;
    int fifteen = 15; /* 長弓手 +6 對劍士 AC 17：要擲 11，15 命中 */
    for (int md = 0; md < MODE_COUNT; md++) {
        match_start(&m, &map, FAC_KINGDOM, FAC_KINGDOM, roll_fixed, &fifteen);
        m.g.mode = (GameMode)md;
        CHECK(commander_of(&m.g, 1) == 8 && is_commander(m.g.units[8].type));
        place(&m.g, 1, 5, 2);
        place(&m.g, 8, 6, 2);
        m.g.units[8].hp = 1;
        Cmd c = cmd(CMD_ACTIVATE, 1, 0, 0);
        match_command(&m, 0, &c, &out);
        c = cmd(CMD_SHOOT, 1, 8, 0);
        CHECK(match_command(&m, 0, &c, &out) == OK);
        if (md == MODE_DECAP) /* 斬首：指揮官倒下就結束 */
            CHECK(m.g.over && m.g.winner_seat == 0 && out.ev[out.n - 1].reason == OVER_COMMANDER);
        else /* 殲滅：還有人活著就繼續 */
            CHECK(!m.g.over);
    }
}

static void test_opportunity_attack(void)
{
    Map map = test_map();
    Match m;
    EventList out;
    /* 遊俠離開盾衛身邊：盾衛藉機攻擊（擲 20 爆擊：1d6+2 擲 6、6 → 14，聖甲 −1 → 13） */
    int twenty = 20;
    match_start(&m, &map, FAC_KINGDOM, FAC_DWARF, roll_fixed, &twenty);
    place(&m.g, 3, 5, 0);
    place(&m.g, 8, 6, 0);
    Cmd c = cmd(CMD_ACTIVATE, 3, 0, 0);
    match_command(&m, 0, &c, &out);
    c = cmd(CMD_MOVE, 3, 4, 0);
    CHECK(match_command(&m, 0, &c, &out) == OK);
    CHECK(out.n == 3 && out.ev[0].type == EV_REACT && out.ev[0].amount == 1);
    CHECK(out.ev[1].type == EV_ATTACK && out.ev[1].unit == 8 && out.ev[1].target == 3 && out.ev[1].dmg == 13);
    CHECK(out.ev[2].type == EV_MOVE && m.g.units[3].x == 4 && m.g.units[3].hp == 3);
    CHECK(m.g.units[8].reacted && !m.g.expect);
    /* 一回合只藉機攻擊一次 */
    place(&m.g, 8, 5, 0);
    c = cmd(CMD_MOVE, 3, 3, 0);
    CHECK(match_command(&m, 0, &c, &out) == OK && out.n == 1 && out.ev[0].type == EV_MOVE);

    /* 翻滾不會被藉機攻擊，翻完隱身 */
    match_start(&m, &map, FAC_KINGDOM, FAC_DWARF, roll_fixed, &twenty);
    place(&m.g, 3, 5, 0);
    place(&m.g, 8, 6, 0);
    c = cmd(CMD_ACTIVATE, 3, 0, 0);
    match_command(&m, 0, &c, &out);
    c = (Cmd){.type = CMD_SKILL, .unit = 3, .slot = 1, .x = 2, .y = 0};
    CHECK(match_command(&m, 0, &c, &out) == OK);
    CHECK(out.ev[0].type == EV_SKILL && out.ev[0].amount == out.n - 1);
    for (int i = 0; i < out.n; i++)
        CHECK(out.ev[i].type != EV_ATTACK);
    CHECK(m.g.units[3].x == 2 && m.g.units[3].st[ST_HIDDEN] && !targetable(&m.g, 1, 3));
    CHECK(m.g.units[3].cd[1] == SKILLS[SK_TUMBLE].cooldown && m.g.acted);

    /* 守備：敵人走進相鄰格就被打 */
    match_start(&m, &map, FAC_KINGDOM, FAC_DWARF, roll_fixed, &twenty);
    place(&m.g, 0, 3, 0);
    place(&m.g, 8, 6, 0);
    m.g.units[8].st[ST_GUARD] = 1;
    c = cmd(CMD_ACTIVATE, 0, 0, 0);
    match_command(&m, 0, &c, &out);
    c = cmd(CMD_MOVE, 0, 5, 0);
    CHECK(match_command(&m, 0, &c, &out) == OK);
    CHECK(out.n == 2 && out.ev[0].type == EV_MOVE && out.ev[1].type == EV_ATTACK && out.ev[1].unit == 8);
    CHECK(!m.g.expect && m.g.active_unit == 0);
}

static void test_skill_resolution(void)
{
    Map map = test_map();
    Match m;
    EventList out;
    /* 盾擊：命中（要擲 13−6 = 7）傷害 1d8+3 擲 1 → 4，推退 2 格並倒地（矮人頑強，只退 1 格） */
    RollSeq rs = {{15, 1}, 2, 0};
    match_start(&m, &map, FAC_KINGDOM, FAC_DWARF, roll_seq, &rs);
    CHECK(m.g.units[11].type == U_DW_GUNNER);
    place(&m.g, 0, 5, 0);
    place(&m.g, 11, 6, 0);
    Cmd c = cmd(CMD_ACTIVATE, 0, 0, 0);
    match_command(&m, 0, &c, &out);
    c = (Cmd){.type = CMD_SKILL, .unit = 0, .slot = 0, .x = 6, .y = 0};
    CHECK(match_command(&m, 0, &c, &out) == OK);
    CHECK(out.ev[0].type == EV_SKILL && out.ev[0].amount == 3 && out.n == 4);
    CHECK(out.ev[1].effect == EFF_HIT && out.ev[1].hit && out.ev[1].dmg == 4);
    Unit *gn = &m.g.units[11];
    CHECK(gn->x == 7 && gn->y == 0 && gn->st[ST_PRONE] && gn->hp == 14 - 4);
    CHECK(m.g.units[0].cd[0] == 2 && m.g.acted && m.g.active_unit == 0);
    apply(&m.g, (Event){.type = EV_ROUND, .round = 1});
    CHECK(m.g.units[0].cd[0] == 1);

    /* 推去撞地圖邊緣：多受 2 */
    RollSeq rs2 = {{15, 1}, 2, 0};
    match_start(&m, &map, FAC_KINGDOM, FAC_DWARF, roll_seq, &rs2);
    place(&m.g, 0, 11, 0);
    place(&m.g, 11, 12, 0);
    c = cmd(CMD_ACTIVATE, 0, 0, 0);
    match_command(&m, 0, &c, &out);
    c = (Cmd){.type = CMD_SKILL, .unit = 0, .slot = 0, .x = 12, .y = 0};
    CHECK(match_command(&m, 0, &c, &out) == OK);
    CHECK(m.g.units[11].x == 12 && m.g.units[11].hp == 14 - 4 - PUSH_DAMAGE);

    /* 治療：1d8+4，不超過上限，並解除著火 */
    int eight = 8;
    match_start(&m, &map, FAC_KINGDOM, FAC_DWARF, roll_fixed, &eight);
    place(&m.g, 2, 5, 0);
    place(&m.g, 1, 7, 0);
    m.g.units[1].hp = 5;
    m.g.units[1].st[ST_BURN] = 2;
    c = cmd(CMD_ACTIVATE, 2, 0, 0);
    match_command(&m, 0, &c, &out);
    c = (Cmd){.type = CMD_SKILL, .unit = 2, .slot = 0, .x = 7, .y = 0};
    CHECK(match_command(&m, 0, &c, &out) == OK);
    CHECK(m.g.units[1].hp == UNIT_STATS[U_LONGBOW].max_hp && !m.g.units[1].st[ST_BURN]);

    /* 自爆：周圍 8 格敵我都受 2d6+2，自己陣亡；綠皮這一輪還能再動 */
    int six = 6;
    match_start(&m, &map, FAC_GREENSKIN, FAC_KINGDOM, roll_fixed, &six);
    int gob = 4;
    CHECK(m.g.units[gob].type == U_GS_GOBLIN);
    place(&m.g, gob, 5, 0);
    place(&m.g, 8, 6, 1); /* 劍士在斜角 */
    place(&m.g, 1, 4, 0); /* 自己的斧手 */
    place(&m.g, 9, 9, 0); /* 長弓手在遠處 */
    c = cmd(CMD_ACTIVATE, gob, 0, 0);
    match_command(&m, 0, &c, &out);
    c = (Cmd){.type = CMD_SKILL, .unit = gob, .slot = 1, .x = 5, .y = 0};
    CHECK(match_command(&m, 0, &c, &out) == OK);
    CHECK(m.g.units[8].hp == 30 - 13 && m.g.units[1].hp == 16 - 14 && m.g.units[9].hp == 14);
    CHECK(!unit_alive(&m.g.units[gob]) && m.g.active_unit == -1 && m.g.turn_seat == 0);

    /* 每個技能都至少能在某個位置合法施放，而且 server 處理得了、客戶端套用後狀態一致 */
    int seven = 7;
    for (int f = 0; f < FACTION_COUNT; f++)
        for (int i = 0; i < FACTIONS[f].count; i++)
            for (int slot = 0; slot < SKILL_SLOTS; slot++) {
                match_start(&m, &map, (Faction)f, (Faction)((f + 1) % FACTION_COUNT), roll_fixed, &seven);
                for (int u = 0; u < NUM_UNITS; u++)
                    m.g.units[u].hp = m.g.units[u].present ? 5 : 0; /* 治療要有人受傷 */
                place(&m.g, i, 5, 2);
                place(&m.g, 8, 6, 2);       /* 相鄰的敵人 */
                place(&m.g, i == 0 ? 1 : 0, 4, 2); /* 相鄰的隊友 */
                m.g.units[i].st[ST_HIDDEN] = 1;    /* 背刺要隱身 */
                c = cmd(CMD_ACTIVATE, i, 0, 0);
                CHECK(match_command(&m, 0, &c, &out) == OK);
                int done = 0;
                GameState client = m.g;
                for (int y = 0; y < MAP_H && !done; y++)
                    for (int x = 0; x < MAP_W && !done; x++)
                        if (validate_skill(&m.g, 0, i, slot, x, y) == OK) {
                            c = (Cmd){.type = CMD_SKILL, .unit = i, .slot = slot, .x = x, .y = y};
                            CHECK(match_command(&m, 0, &c, &out) == OK);
                            for (int k = 0; k < out.n; k++)
                                apply_event(&client, &out.ev[k]);
                            char a[PROTO_MAX_LINE], b[PROTO_MAX_LINE];
                            fmt_snapshot(a, sizeof(a), &m.g);
                            fmt_snapshot(b, sizeof(b), &client);
                            CHECK(strcmp(a, b) == 0 && !client.expect);
                            done = 1;
                        }
                if (!done)
                    fprintf(stderr, "  放不出技能：%s\n", SKILLS[UNIT_STATS[FACTIONS[f].roster[i]].skills[slot]].label);
                CHECK(done);
            }
}

static void test_match_forfeit(void)
{
    Map map = test_map();
    int six = 6;
    Match m;
    EventList out;
    match_start(&m, &map, FAC_KINGDOM, FAC_KINGDOM, roll_fixed, &six);
    match_forfeit(&m, 1, OVER_DISCONNECT, &out);
    CHECK(out.n == 1 && out.ev[0].winner_seat == 0);
    match_forfeit(&m, 0, OVER_SURRENDER, &out);
    CHECK(out.n == 0);
}

static int event_counts[EV_GAME_OVER + 1];
static int skill_counts[SKILL_COUNT];

/* 兩個「client」只靠 server 送出的文字事件更新自己的狀態，每一步都要跟 server 一致 */
static int play_one_game(Faction f0, Faction f1, unsigned seed)
{
    Map map = test_map();
    unsigned dice_seed = seed * 7919u + 1;
    Match m;
    match_start(&m, &map, f0, f1, roll_rand_r, &dice_seed);
    GameState client[NUM_SEATS] = {m.g, m.g};
    unsigned agent_seed = seed;
    for (int step = 0; step < 5000 && !m.g.over; step++) {
        int seat = m.g.turn_seat;
        Cmd c = bot_pick(&client[seat], &agent_seed);
        char line[PROTO_MAX_LINE];
        int n = fmt_cmd(line, sizeof(line), &c);
        line[n - 1] = '\0';
        Cmd got;
        EventList out;
        if (parse_cmd(line, &got) != OK || match_command(&m, seat, &got, &out) != OK)
            return 0;
        for (int i = 0; i < out.n; i++) {
            event_counts[out.ev[i].type]++;
            if (out.ev[i].type == EV_SKILL)
                skill_counts[unit_skill(&m.g.units[out.ev[i].unit], out.ev[i].aux)]++;
            n = fmt_event(line, sizeof(line), &out.ev[i]);
            line[n - 1] = '\0';
            for (int s = 0; s < NUM_SEATS; s++) {
                SrvMsg msg;
                if (parse_srv(line, &msg) != OK || msg.ev.seq != client[s].last_seq + 1)
                    return 0;
                apply_event(&client[s], &msg.ev);
            }
        }
        char want[PROTO_MAX_LINE], have[PROTO_MAX_LINE];
        fmt_snapshot(want, sizeof(want), &m.g);
        for (int s = 0; s < NUM_SEATS; s++) {
            fmt_snapshot(have, sizeof(have), &client[s]);
            if (strcmp(want, have) != 0 || client[s].over != m.g.over)
                return 0;
        }
    }
    return m.g.over;
}

static void test_full_games(void)
{
    const int per = 15;
    int ok = 0, total = 0;
    for (int a = 0; a < FACTION_COUNT; a++)
        for (int b = 0; b < FACTION_COUNT; b++)
            for (int i = 0; i < per; i++) {
                ok += play_one_game((Faction)a, (Faction)b, (unsigned)(a * 1000 + b * 100 + i + 1));
                total++;
            }
    CHECK(ok == total);
    printf("  模擬對戰：%d/%d 場（16 種陣營組合）兩邊狀態始終一致；藉機攻擊 %d 次\n", ok, total,
           event_counts[EV_REACT]);
    int unused = 0; /* 每個技能都要真的用到，不然那段規則等於沒被測到 */
    for (int k = 1; k < SKILL_COUNT; k++)
        if (skill_counts[k] == 0) {
            fprintf(stderr, "  沒有用到技能：%s\n", SKILLS[k].label);
            unused++;
        }
    CHECK(unused == 0);
}

int main(void)
{
    test_map_and_init();
    test_move();
    test_action_economy();
    test_attack_modifiers();
    test_damage_rules();
    test_statuses();
    test_turn_order();
    test_skill_validate();
    test_linebuf();
    test_parse_cmd();
    test_srv_roundtrip();
    test_snapshot_roundtrip();
    test_kill_points();
    test_match_basics();
    test_gang_up();
    test_d20_attack();
    test_decapitation();
    test_opportunity_attack();
    test_skill_resolution();
    test_match_forfeit();
    test_full_games();

    if (failures) {
        fprintf(stderr, "%d / %d 個檢查失敗\n", failures, checks);
        return 1;
    }
    printf("全部通過（%d 個檢查）\n", checks);
    return 0;
}
