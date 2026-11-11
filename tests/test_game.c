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
    /* 一次啟動射擊最多一次；矮人連擊兩次 */
    GameState g = setup(FAC_KINGDOM, FAC_DWARF);
    place(&g, 1, 5, 2);
    place(&g, 10, 8, 2); /* 長弓手對火銃手，距離 3 */
    activate(&g, 1);
    CHECK(validate_shoot(&g, 0, 1, 10) == OK);
    apply(&g, (Event){.type = EV_ATTACK, .unit = 1, .target = 10, .kind = ATK_SHOOT, .splash = -1});
    CHECK(g.shots == 1 && g.ap == 1);
    CHECK(validate_shoot(&g, 0, 1, 10) == E_BAD_STATE);
    end_act(&g, 1);

    activate(&g, 10);
    CHECK(attack_limit(&g, 10) == 2);
    int first = fate_bonus(&g, 10, 1, ATK_SHOOT);
    apply(&g, (Event){.type = EV_ATTACK, .unit = 10, .target = 1, .kind = ATK_SHOOT, .splash = -1});
    CHECK(validate_shoot(&g, 1, 10, 1) == OK);
    CHECK(fate_bonus(&g, 10, 1, ATK_SHOOT) == first + 1); /* 齊射：第二發命運骰 +1 */
}

static void test_attack_modifiers(void)
{
    /* 掩體、盾牆、穿刺、標記 */
    GameState g = setup(FAC_GREENSKIN, FAC_DWARF);
    place(&g, 6, 5, 2);  /* 投矛手（席位 0 第 7 名） */
    place(&g, 10, 8, 3); /* 火銃手站森林 */
    place(&g, 8, 9, 0);  /* 盾衛先放遠 */
    CHECK(g.units[6].type == U_GS_SPEAR);
    activate(&g, 6);
    CHECK(tile_is_cover(&g, 8, 3));
    CHECK(attack_mode(&g, 6, 10, ATK_SHOOT) == 0); /* 穿刺無視掩體 */
    place(&g, 8, 9, 3);                            /* 盾衛站到旁邊 */
    CHECK(attack_mode(&g, 6, 10, ATK_SHOOT) == -1); /* 盾牆：劣勢 */
    g.units[10].marked = 1;
    CHECK(attack_mode(&g, 6, 10, ATK_SHOOT) == 0); /* 標記抵銷 */

    /* 腐臭：攻擊者在敵方旗手 2 格內，命運骰 −1 */
    GameState p = setup(FAC_KINGDOM, FAC_PLAGUE);
    CHECK(p.units[10].type == U_PL_BANNER && p.units[11].type == U_PL_ASSASSIN);
    place(&p, 0, 5, 1);
    place(&p, 11, 6, 1);
    place(&p, 10, 9, 8);
    int far = fate_bonus(&p, 0, 11, ATK_MELEE);
    place(&p, 10, 5, 3);
    CHECK(fate_bonus(&p, 0, 11, ATK_MELEE) == far - 1);
}

static void test_damage_rules(void)
{
    GameState g = setup(FAC_GREENSKIN, FAC_PLAGUE);
    CHECK(final_damage(&g, 1, 8, ATK_MELEE, 5) == 4); /* 腐皮：3 以上減 1 */
    CHECK(final_damage(&g, 1, 8, ATK_MELEE, 2) == 2);
    activate(&g, 1);
    g.moved = 1;
    CHECK(final_damage(&g, 1, 8, ATK_MELEE, 5) == 5 + 2 - 1); /* 綠皮衝鋒 */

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

    GameState f = setup(FAC_GREENSKIN, FAC_KINGDOM);
    CHECK(f.units[7].type == U_GS_SHAMAN);
    place(&f, 7, 5, 2);
    place(&f, 1, 6, 3);  /* 2 格內 */
    place(&f, 2, 9, 2);  /* 太遠 */
    activate(&f, 7);
    apply(&f, (Event){.type = EV_SKILL, .unit = 7, .target = -1, .aux = -1, .splash = -1});
    CHECK(f.units[7].buff_dmg == 2 && f.units[1].buff_dmg == 2 && f.units[2].buff_dmg == 0); /* 狂熱 */
    CHECK(f.units[7].skill_used && validate_skill(&f, 0, 7, -1) == E_ALREADY_DONE);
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
    CHECK(g.units[8].infected && g.units[8].hp == 27); /* 劍士是指揮官，29 血 */
    CHECK(g.turn_seat == 0); /* 還剩 1 點，換人要等結束 */
    end_act(&g, 4);
    activate(&g, 8);
    CHECK(g.units[8].hp == 27); /* 啟動時不再扣血 */

    GameState k = setup(FAC_KINGDOM, FAC_PLAGUE);
    place(&k, 2, 1, 4);
    place(&k, 0, 2, 4);
    k.units[0].infected = 1;
    activate(&k, 2);
    CHECK(validate_heal(&k, 0, 2, 0) == OK); /* 滿血但感染，也可以治療 */
    apply(&k, (Event){.type = EV_HEAL, .unit = 2, .target = 0, .amount = 3, .splash = -1});
    CHECK(!k.units[0].infected);

    GameState h = setup(FAC_KINGDOM, FAC_PLAGUE);
    CHECK(h.units[8].type == U_PL_HULK);
    place(&h, 0, 5, 2);
    place(&h, 8, 6, 2);
    activate(&h, 0);
    apply(&h, (Event){.type = EV_ATTACK, .unit = 0, .target = 8, .kind = ATK_MELEE, .hit = 0, .splash = -1});
    CHECK(h.units[0].infected); /* 膿皮 */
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

static void test_match_rage(void)
{
    /* 綠皮怒氣：每次啟動的第一次攻擊擲出大失誤，自動重擲一次 */
    Map map = test_map();
    Match m;
    EventList out;
    RollSeq rs = {{1, 5, 3}, 3, 0}; /* 擲 1（斧手近戰沒有修正 → 大失誤）→ 重擲 5 重擊；傷害骰 3 */
    match_start(&m, &map, FAC_GREENSKIN, FAC_KINGDOM, roll_seq, &rs);
    CHECK(m.g.units[1].type == U_GS_AXE);
    place(&m.g, 1, 5, 2);
    place(&m.g, 8, 6, 2);
    Cmd c = cmd(CMD_ACTIVATE, 1, 0, 0);
    match_command(&m, 0, &c, &out);
    c = cmd(CMD_MELEE, 1, 8, 0);
    CHECK(match_command(&m, 0, &c, &out) == OK);
    CHECK(out.ev[0].roll == 1 && out.ev[0].reroll == 5 && out.ev[0].hit && out.ev[0].need == 5);
    /* 斧手 1d6+1 擲 3 → 4，重擊 ×1.25 → 5，劍士聖甲 −1 → 4 */
    CHECK(out.ev[0].dmg == 4);
}

/* 找一格河流：左邊一格是平地（目標站這裡）、再左邊能站人（攻擊者站這裡）；擊退掉河的測試用 */
static int river_spot(const Map *mp, int *rx, int *ry)
{
    for (int y = 0; y < MAP_H; y++)
        for (int x = 2; x < MAP_W; x++)
            if (mp->tiles[y][x] == TILE_RIVER && mp->tiles[y][x - 1] == TILE_PLAIN &&
                (mp->tiles[y][x - 2] == TILE_PLAIN || mp->tiles[y][x - 2] == TILE_FOREST)) {
                *rx = x;
                *ry = y;
                return 1;
            }
    return 0;
}

static void test_fate_dice(void)
{
    CHECK(fate_damage(1, 5) == 0 && fate_damage(2, 5) == 5 && fate_damage(3, 5) == 5);
    CHECK(fate_damage(4, 5) == 7 && fate_damage(5, 4) == 5 && fate_damage(6, 5) == 8);
    CHECK(strcmp(fate_name(1), "大失誤") == 0 && strcmp(fate_name(6), "爆擊") == 0);

    Map map = test_map();
    Match m;
    EventList out;
    /* 大失誤 → 滑倒：長弓手近戰（門檻 10 → 修正 0）擲 1，糗事骰 1 = 滑倒，方向骰 2 = 往左滑 */
    RollSeq rs = {{1, 1, 2}, 3, 0};
    match_start(&m, &map, FAC_KINGDOM, FAC_DWARF, roll_seq, &rs);
    place(&m.g, 1, 5, 2);
    place(&m.g, 8, 6, 2);
    int hp = m.g.units[1].hp;
    Cmd c = cmd(CMD_ACTIVATE, 1, 0, 0);
    match_command(&m, 0, &c, &out);
    c = cmd(CMD_MELEE, 1, 8, 0);
    CHECK(match_command(&m, 0, &c, &out) == OK);
    CHECK(out.n >= 2 && !out.ev[0].hit && out.ev[1].type == EV_FUMBLE && out.ev[1].aux == FUMBLE_SLIP);
    CHECK(m.g.units[1].hp == hp - FUMBLE_SLIP_DAMAGE && m.g.active_unit == -1); /* 滑倒：行動直接結束 */
    CHECK(out.ev[2].type == EV_KNOCK && m.g.units[1].x == 4); /* 往左滑了一格 */
    CHECK(m.g.units[8].hp == UNIT_STATS[U_DW_SHIELD].max_hp);

    /* 爆擊 → 擊退：目標被推進河裡淘汰 */
    int rx, ry;
    CHECK(river_spot(&map, &rx, &ry));
    int six = 6;
    match_start(&m, &map, FAC_KINGDOM, FAC_DWARF, roll_fixed, &six);
    place(&m.g, 0, rx - 2, ry);
    place(&m.g, 8, rx - 1, ry);
    m.g.units[8].hp = 99;
    c = cmd(CMD_ACTIVATE, 0, 0, 0);
    match_command(&m, 0, &c, &out);
    c = cmd(CMD_MELEE, 0, 8, 0);
    CHECK(match_command(&m, 0, &c, &out) == OK);
    CHECK(out.ev[0].need == 6 && out.ev[1].type == EV_KNOCK && out.ev[1].aux == KNOCK_DROWN);
    CHECK(!unit_alive(&m.g.units[8]) && m.g.units[8].x == rx);
}

static void test_decapitation(void)
{
    Map map = test_map();
    Match m;
    EventList out;
    int three = 3;
    for (int md = 0; md < MODE_COUNT; md++) {
        match_start(&m, &map, FAC_KINGDOM, FAC_KINGDOM, roll_fixed, &three);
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
    test_match_rage();
    test_fate_dice();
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
