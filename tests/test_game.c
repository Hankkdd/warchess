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
    apply(g, (Event){.type = EV_ACTIVATE, .unit = unit, .splash = -1});
}

static void end_act(GameState *g, int unit)
{
    apply(g, (Event){.type = EV_END_ACT, .unit = unit, .splash = -1});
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
    CHECK(strcmp(skill_name(SK_DRAIN), "汲取") == 0 && skill_name(SK_NONE) == NULL);
}

static void test_move(void)
{
    GameState g = setup(FAC_KINGDOM, FAC_DWARF);
    CHECK(move_cost(&g, 0, 3, 4) == 2);
    CHECK(move_cost(&g, 0, 6, 4) == -1); /* 河流 */
    activate(&g, 0);
    CHECK(validate_move(&g, 0, 0, 3, 4) == OK);
    CHECK(validate_move(&g, 0, 0, 4, 4) == E_OUT_OF_RANGE); /* 山地花 3，總共 5 */
    CHECK(validate_move(&g, 0, 0, 0, 4) == E_BLOCKED);
    CHECK(validate_move(&g, 1, 8, 10, 4) == E_NOT_YOUR_TURN);

    g.units[0].hp = 2; /* 沒有重傷規則：血少也照常移動 */
    CHECK(move_budget(&g, 0) == 3);
}

static void test_attack_limits(void)
{
    /* 第三版：每個兵種只有一種基本攻擊，一次啟動只能攻擊一次 */
    GameState g = setup(FAC_KINGDOM, FAC_DWARF);
    CHECK(g.units[11].type == U_DW_GUNNER);
    place(&g, 1, 5, 2);
    place(&g, 11, 8, 2); /* 長弓手對火銃手，距離 3 */
    place(&g, 0, 7, 2);  /* 劍士貼著火銃手 */
    activate(&g, 1);
    CHECK(validate_melee(&g, 0, 1, 11) == E_BAD_STATE); /* 長弓手不能近戰 */
    CHECK(validate_shoot(&g, 0, 1, 11) == OK);
    apply(&g, (Event){.type = EV_ATTACK, .unit = 1, .target = 11, .kind = ATK_SHOOT, .splash = -1});
    CHECK(g.shots == 1 && g.ap == 1);
    CHECK(validate_shoot(&g, 0, 1, 11) == E_BAD_STATE);
    end_act(&g, 1);

    activate(&g, 11);
    CHECK(attack_limit(&g, 11) == 1);
    apply(&g, (Event){.type = EV_ATTACK, .unit = 11, .target = 0, .kind = ATK_SHOOT, .splash = -1});
    CHECK(validate_shoot(&g, 1, 11, 0) == E_BAD_STATE);
    end_act(&g, 11);
    g.turn_seat = 0; /* 矮人這一輪還能再動，直接切回王國測劍士 */
    activate(&g, 0);
    CHECK(validate_shoot(&g, 0, 0, 11) == E_BAD_STATE); /* 劍士不能射擊 */
    CHECK(validate_melee(&g, 0, 0, 11) == OK);
}

static void test_attack_modifiers(void)
{
    /* 掩體：射擊站在森林、山地的目標劣勢；近戰不受影響 */
    GameState g = setup(FAC_KINGDOM, FAC_DWARF);
    place(&g, 1, 6, 2);
    place(&g, 11, 8, 3); /* 火銃手站森林，距離 3（剛好一半，不算遠） */
    activate(&g, 1);
    CHECK(tile_is_cover(&g, 8, 3));
    CHECK(attack_mode(&g, 1, 11, ATK_SHOOT) == -1);
    g.units[11].marked = 1;
    CHECK(attack_mode(&g, 1, 11, ATK_SHOOT) == 0); /* 標記抵銷 */
    CHECK(attack_mode(&g, 1, 11, ATK_MELEE) == 1);  /* 近戰沒有掩體劣勢，只剩標記的優勢 */

    /* 號令：命中 +2 */
    GameState d = setup(FAC_DWARF, FAC_KINGDOM);
    int before = attack_bonus(&d, 0, 8, ATK_MELEE);
    d.units[0].buff_need = -2;
    CHECK(attack_bonus(&d, 0, 8, ATK_MELEE) == before + 2);
}

static void test_damage_rules(void)
{
    GameState g = setup(FAC_GREENSKIN, FAC_PLAGUE);
    CHECK(final_damage(&g, 1, 8, ATK_MELEE, 5) == 5); /* 第三版沒有腐皮、沒有綠皮衝鋒加傷 */
    activate(&g, 1);
    g.moved = 1;
    CHECK(final_damage(&g, 1, 8, ATK_MELEE, 5) == 5);

    GameState p = setup(FAC_PLAGUE, FAC_KINGDOM);
    CHECK(p.units[3].type == U_PL_ASSASSIN);
    CHECK(final_damage(&p, 3, 8, ATK_MELEE, 4) == 3); /* 目標是王國：聖甲 −1 */
    CHECK(final_damage(&p, 3, 8, ATK_MELEE, 1) == 1); /* 聖甲最少留 1 */
    p.units[8].infected = 1;
    CHECK(final_damage(&p, 3, 8, ATK_MELEE, 4) == 4 + 2 + 2 - 1); /* 處決 +2、感染 +2、聖甲 −1 */
    CHECK(final_damage(&p, 4, 8, ATK_SHOOT, 1) == 2);         /* 感染 +2、聖甲 −1 */

    GameState d = setup(FAC_DWARF, FAC_KINGDOM);
    CHECK(d.units[1].type == U_DW_CAPTAIN);
    place(&d, 1, 5, 2);
    place(&d, 4, 6, 2);
    activate(&d, 1);
    CHECK(validate_skill(&d, 0, 1, 4) == OK);
    apply(&d, (Event){.type = EV_SKILL, .unit = 1, .target = 4, .aux = -1, .splash = -1});
    CHECK(d.units[4].buff_need == -2 && d.units[4].buff_dmg == 2); /* 號令：門檻 −2、傷害 +2 */
    CHECK(final_damage(&d, 4, 8, ATK_MELEE, 2) == 3); /* 號令 +2、聖甲 −1 */

}

static void test_turn_order(void)
{
    /* 王國 4 人 vs 綠皮 8 人：每一輪可以連動「我方剩下人數 ÷ 對方剩下人數」名（無條件進位），
     * 人少的一方不會在最後乾等（第二版規則沒有反擊） */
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
    /* 王國 1、綠皮 3（8÷3）、王國 1、綠皮 3（5÷2）、王國 1、綠皮 2、王國 1 → 雙方一起動完 */
    static const int want[12] = {0, 1, 1, 1, 0, 1, 1, 1, 0, 1, 1, 0};
    CHECK(n == 12 && memcmp(order, want, sizeof(want)) == 0);
    CHECK(!g.counter);
    apply(&g, (Event){.type = EV_ROUND, .round = 1, .splash = -1});
    CHECK(!g.units[0].done && g.turn_seat == 0 && g.round == 2 && g.quota == 1);
}

static void test_infection_and_heal(void)
{
    GameState g = setup(FAC_PLAGUE, FAC_KINGDOM);
    CHECK(g.units[4].type == U_PL_ARCHER);
    place(&g, 4, 6, 2);
    place(&g, 8, 9, 2);
    activate(&g, 4);
    apply(&g, (Event){.type = EV_ATTACK, .unit = 4, .target = 8, .kind = ATK_SHOOT, .hit = 1, .dmg = 2, .splash = -1});
    CHECK(g.units[8].infected && g.units[8].hp == 28); /* 劍士是指揮官，30 血 */
    CHECK(g.turn_seat == 0); /* 還剩 1 點，換人要等結束 */
    end_act(&g, 4);
    activate(&g, 8);
    CHECK(g.units[8].hp == 28); /* 啟動時不再扣血 */

    GameState k = setup(FAC_KINGDOM, FAC_PLAGUE);
    place(&k, 2, 1, 4);
    place(&k, 0, 2, 4);
    k.units[0].infected = 1;
    activate(&k, 2);
    CHECK(validate_heal(&k, 0, 2, 0) == OK); /* 滿血但感染，也可以治療 */
    apply(&k, (Event){.type = EV_HEAL, .unit = 2, .target = 0, .amount = 3, .splash = -1});
    CHECK(!k.units[0].infected);

}

static void test_skills(void)
{
    GameState d = setup(FAC_DWARF, FAC_KINGDOM);
    CHECK(d.units[1].type == U_DW_CAPTAIN && d.units[1].x == 0 && d.units[1].y == 4);
    activate(&d, 1);
    CHECK(validate_skill(&d, 0, 1, 0) == OK);  /* 盾衛在 (1,4) */
    CHECK(validate_skill(&d, 0, 1, 2) == OK);  /* 火銃手在 (0,3) */
    CHECK(validate_skill(&d, 0, 1, 4) == E_OUT_OF_RANGE);
    apply(&d, (Event){.type = EV_SKILL, .unit = 1, .target = 0, .aux = -1, .splash = -1});
    CHECK(d.units[0].buff_need == -2);

    GameState g = setup(FAC_GREENSKIN, FAC_KINGDOM);
    activate(&g, 0);
    CHECK(validate_skill(&g, 0, 0, -1) == OK);
    apply(&g, (Event){.type = EV_SKILL, .unit = 0, .target = -1, .aux = -1, .splash = -1});
    CHECK(g.units[0].skill_used && g.units[1].move_bonus == 1);
    CHECK(validate_skill(&g, 0, 0, -1) == E_ALREADY_DONE);

    GameState e = setup(FAC_GREENSKIN, FAC_PLAGUE);
    int gob = 4;
    CHECK(e.units[gob].type == U_GS_GOBLIN);
    place(&e, gob, 6, 1);
    place(&e, 8, 7, 2); /* 腐屍巨漢在斜角 */
    place(&e, 1, 5, 1); /* 自己人在旁邊 */
    place(&e, 9, 9, 7); /* 疫病祭司在遠處 */
    int hulk_hp = e.units[8].hp, axe_hp = e.units[1].hp, far_hp = e.units[9].hp;
    activate(&e, gob);
    apply(&e, (Event){.type = EV_SKILL, .unit = gob, .target = -1, .amount = 6, .aux = -1, .splash = -1});
    CHECK(e.units[8].hp == hulk_hp - 5 && e.units[1].hp == axe_hp - 6 && e.units[9].hp == far_hp);
    /* 綠皮 8 人對腐沼 6 人，這一輪可以連動 2 名：自爆之後還是綠皮 */
    CHECK(!unit_alive(&e.units[gob]) && e.active_unit == -1 && e.turn_seat == 0 && e.quota == 1);

    GameState p = setup(FAC_PLAGUE, FAC_KINGDOM);
    activate(&p, 1); /* 疫病祭司 (0,4) */
    CHECK(validate_skill(&p, 0, 1, -1) == E_BAD_TARGET);
    place(&p, 8, 2, 4);
    CHECK(validate_skill(&p, 0, 1, -1) == OK);
    apply(&p, (Event){.type = EV_SKILL, .unit = 1, .target = -1, .aux = -1, .splash = -1});
    CHECK(p.units[8].infected);
}

static void test_objectives_ctrl(void)
{
    GameState g = setup(FAC_DWARF, FAC_GREENSKIN);
    place(&g, 0, 6, 2);  /* 盾衛（控制值 2） */
    place(&g, 9, 5, 1);  /* 斧手（1） */
    place(&g, 10, 7, 1); /* 斧手（1） */
    CHECK(objective_owner(&g, 0) == -1);
    place(&g, 12, 6, 0); /* 哥布林（0） */
    CHECK(objective_owner(&g, 0) == -1);
    place(&g, 8, 6, 1); /* 戰酋（2） */
    CHECK(objective_owner(&g, 0) == 1);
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
    CHECK(parse_cmd("SKILL 4 -1", &c) == OK && c.type == CMD_SKILL && c.target == -1);
    CHECK(parse_cmd("PICK_FACTION DWARF", &c) == OK && c.faction == FAC_DWARF);
    CHECK(parse_cmd("PICK_FACTION ELVES", &c) == E_PARSE);
    CHECK(parse_cmd("PASS", &c) == OK && c.type == CMD_PASS);
    CHECK(parse_cmd("", &c) == E_PARSE);
    CHECK(parse_cmd("MOVE 1 2", &c) == E_PARSE);
    CHECK(parse_cmd("HELLO bad-name", &c) == E_PARSE);
    CHECK(parse_cmd("RECONNECT 7 zz", &c) == E_PARSE);

    Cmd all[] = {
        {.type = CMD_HELLO, .name = "Bob"}, {.type = CMD_RECONNECT, .player_id = 7, .token = "00ff12ab"},
        {.type = CMD_CREATE_ROOM}, {.type = CMD_CREATE_AI_ROOM}, {.type = CMD_JOIN_ROOM, .room_id = 7},
        {.type = CMD_READY}, cmd(CMD_ACTIVATE, 3, 0, 0), cmd(CMD_MOVE, 3, 4, 5), cmd(CMD_SHOOT, 3, 9, 0),
        cmd(CMD_MELEE, 3, 9, 0), cmd(CMD_AIM, 1, 0, 0), cmd(CMD_HEAL, 2, 3, 0), cmd(CMD_MARK, 3, 9, 0),
        cmd(CMD_SKILL, 4, -1, 0), {.type = CMD_CHARGE, .unit = 0, .target = 9, .x = 4, .y = 2},
        cmd(CMD_END_ACTIVATION, 3, 0, 0), {.type = CMD_PASS}, {.type = CMD_PICK_FACTION, .faction = FAC_PLAGUE},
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
        {.type = EV_ACTIVATE, .seq = 1, .unit = 2, .splash = -1},
        {.type = EV_MOVE, .seq = 2, .unit = 2, .x = 3, .y = 4, .splash = -1},
        {.type = EV_ATTACK, .seq = 3, .unit = 9, .target = 5, .kind = ATK_MELEE, .roll = 4, .roll2 = 3, .reroll = 19,
         .need = 11, .hit = 1, .dmg = 7, .splash = 6},
        {.type = EV_CHARGE, .seq = 3, .unit = 0, .target = 9, .kind = ATK_MELEE, .x = 4, .y = 2, .roll = 9, .need = 6,
         .hit = 1, .dmg = 8, .splash = -1},
        {.type = EV_HEAL, .seq = 3, .unit = 2, .target = 3, .amount = 5, .splash = -1},
        {.type = EV_AIM, .seq = 3, .unit = 1, .splash = -1},
        {.type = EV_MARK, .seq = 3, .unit = 3, .target = 9, .splash = -1},
        {.type = EV_SKILL, .seq = 3, .unit = 5, .target = 9, .amount = 4, .aux = 6, .splash = -1},
        {.type = EV_END_ACT, .seq = 4, .unit = 6, .splash = -1},
        {.type = EV_PASS, .seq = 4, .splash = -1},
        {.type = EV_TIMEOUT, .seq = 4, .unit = 5, .splash = -1},
        {.type = EV_ROUND, .seq = 5, .round = 1, .score0 = 2, .splash = -1},
        {.type = EV_GAME_OVER, .seq = 6, .winner_seat = -1, .reason = OVER_ROUNDS, .splash = -1},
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
    g.ap = 1;
    g.counter = 1;
    g.score[0] = 1;
    g.units[1].hp = -2;
    g.units[10].infected = 1;
    g.units[3].buff_need = -2;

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
    CHECK(m.snap.faction[0] == FAC_GREENSKIN && m.snap.counter == 1);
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
    int rounds = 0, passes = 0;
    for (int i = 0; i < 20 && m.g.round == 1; i++) {
        match_timeout(&m, &out);
        for (int k = 0; k < out.n; k++) {
            rounds += out.ev[k].type == EV_ROUND;
            passes += out.ev[k].type == EV_PASS;
        }
    }
    CHECK(rounds == 1 && passes == 0);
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
    m.g.units[0].buff_need = -40; /* 加值再高也一樣 */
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
    g.units[8].marked = 1; /* 標記抵銷 */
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
static int skill_counts[UNIT_TYPE_COUNT];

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
            if (out.ev[i].type == EV_SKILL || out.ev[i].type == EV_CHARGE || out.ev[i].type == EV_AIM ||
                out.ev[i].type == EV_HEAL || out.ev[i].type == EV_MARK)
                skill_counts[m.g.units[out.ev[i].unit].type]++;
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
    printf("  模擬對戰：%d/%d 場（16 種陣營組合）兩邊狀態始終一致；放棄反擊 %d 次\n", ok, total,
           event_counts[EV_PASS]);
    int unused = 0; /* 每個有技能的兵種都要真的用到，不然那段規則等於沒被測到 */
    for (int t = 0; t < UNIT_TYPE_COUNT; t++)
        if (UNIT_STATS[t].skill != SK_NONE && skill_counts[t] == 0) {
            fprintf(stderr, "  沒有用到技能：%s\n", UNIT_STATS[t].label);
            unused++;
        }
    CHECK(unused == 0);
}

int main(void)
{
    test_map_and_init();
    test_move();
    test_attack_limits();
    test_attack_modifiers();
    test_damage_rules();
    test_turn_order();
    test_infection_and_heal();
    test_skills();
    test_objectives_ctrl();
    test_linebuf();
    test_parse_cmd();
    test_srv_roundtrip();
    test_snapshot_roundtrip();
    test_kill_points();
    test_match_basics();
    test_gang_up();
    test_d20_attack();
    test_decapitation();
    test_match_forfeit();
    test_full_games();

    if (failures) {
        fprintf(stderr, "%d / %d 個檢查失敗\n", failures, checks);
        return 1;
    }
    printf("全部通過（%d 個檢查）\n", checks);
    return 0;
}
