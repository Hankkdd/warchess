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

/* 固定點數的骰子 */
/* 固定點數的骰子：每顆骰都擲出 *ctx（超過面數就取最大面） */
static int roll_fixed(void *ctx, int sides)
{
    int v = *(int *)ctx;
    return v > sides ? sides : v;
}

static void place(GameState *g, int unit, int x, int y)
{
    g->units[unit].x = x;
    g->units[unit].y = y;
}

static void activate(GameState *g, int unit)
{
    Event e = {.type = EV_ACTIVATE, .unit = unit};
    apply_event(g, &e);
}

static Event ev_of(EventType t, int unit) { return (Event){.type = t, .unit = unit}; }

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

/* ---- 規則 ----
 * 地圖 maps/map01.txt（11 x 7）：
 *   y0 .....~.f...
 *   y1 0....~m.*.1      席位 0：0 突擊 (0,1)、1 狙擊 (0,2)、2 醫療 (0,4)、3 偵察 (0,5)
 *   y2 0.ff...m..1      席位 1：4 突擊 (10,5)、5 狙擊 (10,4)、6 醫療 (10,2)、7 偵察 (10,1)
 *   y3 ..f..*..f..      據點：(8,1)、(5,3)、(2,5)
 *   y4 0..m...ff.1
 *   y5 0.*.m~....1
 *   y6 ...f.~.....
 */

static void test_map_load(void)
{
    Map m = test_map();
    CHECK(m.id == 1);
    CHECK(m.obj_n == 3);
    CHECK(m.obj_x[1] == 5 && m.obj_y[1] == 3);
    CHECK(m.tiles[1][5] == TILE_RIVER);
    CHECK(m.tiles[2][2] == TILE_FOREST);
    CHECK(m.tiles[1][6] == TILE_MOUNTAIN);
    CHECK(m.tiles[3][5] == TILE_PLAIN); /* 據點本身是平原 */
    Map bad;
    CHECK(map_load(&bad, 9, "maps/no_such_map.txt") != 0);
}

static void test_game_init(void)
{
    Map m = test_map();
    GameState g;
    game_init(&g, &m);
    CHECK(g.round == 1 && g.active_unit == -1);
    CHECK(g.units[0].type == UNIT_ASSAULT && g.units[0].x == 0 && g.units[0].y == 1);
    CHECK(g.units[3].type == UNIT_SCOUT && g.units[3].x == 0 && g.units[3].y == 5);
    CHECK(g.units[4].type == UNIT_ASSAULT && g.units[4].x == 10 && g.units[4].y == 5); /* 跟 0 號對稱 */
    CHECK(g.units[7].type == UNIT_SCOUT && g.units[7].x == 10 && g.units[7].y == 1);
    CHECK(g.units[1].hp == UNIT_STATS[UNIT_SNIPER].max_hp);
}

static void test_move(void)
{
    Map m = test_map();
    GameState g;
    game_init(&g, &m);
    CHECK(move_cost(&g, 0, 1, 1) == 1);
    CHECK(move_cost(&g, 0, 3, 1) == 3);
    CHECK(move_cost(&g, 0, 2, 2) == 4); /* 森林花 2 */
    CHECK(move_cost(&g, 0, 5, 1) == -1); /* 河流 */

    CHECK(validate_move(&g, 0, 0, 1, 1) == E_BAD_STATE); /* 還沒啟動 */
    activate(&g, 0);
    CHECK(validate_move(&g, 0, 0, 3, 1) == OK);           /* 突擊移動力 3 */
    CHECK(validate_move(&g, 0, 0, 4, 1) == E_OUT_OF_RANGE);
    CHECK(validate_move(&g, 0, 0, 0, 2) == E_BLOCKED);    /* 有隊友 */
    CHECK(validate_move(&g, 0, 0, 5, 1) == E_BLOCKED);    /* 河流 */
    CHECK(validate_move(&g, 0, 0, -1, 1) == E_OUT_OF_RANGE);
    CHECK(validate_move(&g, 1, 4, 9, 5) == E_NOT_YOUR_TURN);

    /* 偵察兵移動力 5：繞過山地 */
    game_init(&g, &m);
    activate(&g, 3);
    CHECK(move_cost(&g, 3, 3, 5) == 3);
    CHECK(validate_move(&g, 0, 3, 3, 5) == OK);
    CHECK(move_cost(&g, 3, 4, 6) == 6); /* 只能從森林 (3,6) 進去 */
    CHECK(validate_move(&g, 0, 3, 4, 6) == E_OUT_OF_RANGE);
    Event mv = {.type = EV_MOVE, .unit = 3, .x = 3, .y = 5};
    apply_event(&g, &mv);
    CHECK(g.moved && g.ap == 1 && g.units[3].x == 3);
}

static void test_attack_rules(void)
{
    Map m = test_map();
    GameState g;
    game_init(&g, &m);
    place(&g, 0, 4, 3);
    place(&g, 4, 6, 3); /* 突擊對突擊，距離 2 */
    activate(&g, 0);
    CHECK(validate_shoot(&g, 0, 0, 4) == OK);
    CHECK(attack_need(&g, 0, 4, ATK_SHOOT) == 8 + 2 / 2);
    CHECK(attack_mode(&g, 0, 4, ATK_SHOOT) == 0);
    CHECK(validate_melee(&g, 0, 0, 4) == E_OUT_OF_RANGE);
    CHECK(validate_shoot(&g, 0, 0, 1) == E_BAD_TARGET); /* 自己人 */
    CHECK(validate_shoot(&g, 0, 0, 5) == E_OUT_OF_RANGE);

    place(&g, 4, 7, 2); /* 站進山地：掩體 → 劣勢 */
    CHECK(tile_is_cover(&g, 7, 2));
    CHECK(attack_mode(&g, 0, 4, ATK_SHOOT) == -1);
    g.units[4].marked = 1; /* 被標記：優勢，跟掩體抵銷 */
    CHECK(attack_mode(&g, 0, 4, ATK_SHOOT) == 0);
    CHECK(attack_mode(&g, 0, 4, ATK_MELEE) == 1); /* 近戰不看掩體 */

    place(&g, 4, 5, 3);
    CHECK(validate_melee(&g, 0, 0, 4) == OK);
    CHECK(attack_need(&g, 0, 4, ATK_MELEE) == UNIT_STATS[UNIT_ASSAULT].melee_need);
}

static void test_skills(void)
{
    Map m = test_map();
    GameState g;

    /* 衝鋒：突擊兵，完整 2 點、沒移動過，走到目標旁邊（移動力 3 + 2） */
    game_init(&g, &m);
    place(&g, 4, 4, 3);
    activate(&g, 0);
    CHECK(validate_charge(&g, 0, 0, 4, 4, 2) == OK);          /* (0,1)→(4,2) 花 5 */
    CHECK(validate_charge(&g, 0, 0, 4, 4, 1) == E_OUT_OF_RANGE); /* 不在目標旁邊 */
    CHECK(validate_charge(&g, 0, 0, 1, 0, 3) == E_BAD_TARGET);
    Event ch = {.type = EV_CHARGE, .unit = 0, .target = 4, .x = 4, .y = 2, .hit = 1, .dmg = 7};
    apply_event(&g, &ch);
    CHECK(g.units[0].x == 4 && g.units[0].y == 2 && g.units[4].hp == 12 - 7);
    CHECK(g.active_unit == -1 && g.units[0].done && g.turn_seat == 1); /* 用完整次啟動 */

    game_init(&g, &m);
    activate(&g, 1); /* 狙擊手不能衝鋒 */
    CHECK(validate_charge(&g, 0, 1, 4, 9, 5) == E_BAD_STATE);

    /* 瞄準：狙擊手、沒移動過；瞄準後不能移動，下一發傷害加倍（由 server 算） */
    CHECK(validate_aim(&g, 0, 1) == OK);
    Event aim = {.type = EV_AIM, .unit = 1};
    apply_event(&g, &aim);
    CHECK(g.aimed && g.ap == 1);
    CHECK(validate_aim(&g, 0, 1) == E_NO_AP);
    CHECK(validate_move(&g, 0, 1, 1, 2) == E_BAD_STATE);
    game_init(&g, &m);
    activate(&g, 1);
    Event mv = {.type = EV_MOVE, .unit = 1, .x = 1, .y = 2};
    apply_event(&g, &mv);
    CHECK(validate_aim(&g, 0, 1) == E_NO_AP); /* 只剩 1 點，瞄準完就不能射 */

    /* 治療：醫療兵、相鄰、不滿血、不能治療自己 */
    game_init(&g, &m);
    place(&g, 3, 1, 4);
    activate(&g, 2);
    CHECK(validate_heal(&g, 0, 2, 3) == E_BAD_TARGET); /* 滿血 */
    g.units[3].hp = 2;
    CHECK(validate_heal(&g, 0, 2, 3) == OK);
    CHECK(validate_heal(&g, 0, 2, 2) == E_BAD_TARGET);
    CHECK(validate_heal(&g, 0, 2, 4) == E_BAD_TARGET);
    g.units[1].hp = 1;
    CHECK(validate_heal(&g, 0, 2, 1) == E_OUT_OF_RANGE); /* (0,2) 跟 (0,4) 不相鄰 */
    Event heal = {.type = EV_HEAL, .unit = 2, .target = 3, .amount = 20};
    apply_event(&g, &heal);
    CHECK(g.units[3].hp == UNIT_STATS[UNIT_SCOUT].max_hp); /* 不超過上限 */

    /* 標記：偵察兵、射程內、到回合結束 */
    game_init(&g, &m);
    place(&g, 7, 4, 5);
    activate(&g, 3);
    CHECK(validate_mark(&g, 0, 3, 7) == OK);
    CHECK(validate_mark(&g, 0, 3, 4) == E_OUT_OF_RANGE);
    Event mk = {.type = EV_MARK, .unit = 3, .target = 7};
    apply_event(&g, &mk);
    CHECK(g.units[7].marked);
    CHECK(validate_mark(&g, 0, 3, 7) == E_BAD_TARGET); /* 已經標記過 */
    Event r = {.type = EV_ROUND, .round = 1};
    apply_event(&g, &r);
    CHECK(!g.units[7].marked);
}

static void test_turn_passing(void)
{
    Map m = test_map();
    GameState g;
    game_init(&g, &m);

    activate(&g, 0);
    Event e = {.type = EV_MOVE, .unit = 0, .x = 1, .y = 1};
    apply_event(&g, &e);
    e = (Event){.type = EV_MOVE, .unit = 0, .x = 2, .y = 1};
    apply_event(&g, &e);
    CHECK(g.active_unit == -1); /* 行動點用完自動結束 */
    CHECK(g.units[0].done == 1);
    CHECK(g.turn_seat == 1);

    /* 席位 1 的隊員全部行動完，之後席位 0 連續啟動 */
    for (int u = 4; u < 8; u++) {
        g.turn_seat = 1;
        activate(&g, u);
        e = ev_of(EV_END_ACT, u);
        apply_event(&g, &e);
    }
    CHECK(g.turn_seat == 0);
    activate(&g, 1);
    e = ev_of(EV_END_ACT, 1);
    apply_event(&g, &e);
    CHECK(g.turn_seat == 0); /* 對方沒有可啟動的，同一方繼續 */
    CHECK(!game_round_over(&g));
}

static void test_timeout_rules(void)
{
    Map m = test_map();
    GameState g;
    game_init(&g, &m);
    CHECK(timeout_unit(&g) == 0); /* 還沒選人：第一名可以啟動的隊員 */
    Event e = {.type = EV_TIMEOUT, .unit = 0};
    apply_event(&g, &e);
    CHECK(g.units[0].done && g.active_unit == -1 && g.turn_seat == 1);

    activate(&g, 5); /* 啟動中逾時：結束這名隊員 */
    CHECK(timeout_unit(&g) == 5);
    e.unit = 5;
    apply_event(&g, &e);
    CHECK(g.units[5].done && g.active_unit == -1 && g.turn_seat == 0);
    CHECK(timeout_unit(&g) == 1); /* 0 號已經動過 */
}

static void test_objectives(void)
{
    Map m = test_map();
    GameState g;
    game_init(&g, &m);
    CHECK(objective_owner(&g, 1) == -1);
    place(&g, 0, 5, 2); /* 中央據點 (5,3) 旁邊 */
    CHECK(objective_owner(&g, 1) == 0);
    place(&g, 4, 5, 4);
    CHECK(objective_owner(&g, 1) == -1); /* 人數一樣：沒有人佔領 */
    place(&g, 5, 6, 3);
    CHECK(objective_owner(&g, 1) == 1);
    g.units[5].hp = 0; /* 陣亡的不算 */
    CHECK(objective_owner(&g, 1) == -1);

    place(&g, 3, 2, 5); /* 偵察兵站在左下據點上 */
    g.score[0] = 4;
    g.score[1] = 1;
    int sc[2];
    round_scores(&g, sc);
    CHECK(sc[0] == 5 && sc[1] == 1); /* 總分累加 */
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
    CHECK(linebuf_pop(&lb, line, sizeof(line)) == 1);
    CHECK(strcmp(line, "HELLO Alice") == 0);
    CHECK(linebuf_pop(&lb, line, sizeof(line)) == 1);
    CHECK(strcmp(line, "READY") == 0);
    CHECK(linebuf_pop(&lb, line, sizeof(line)) == 0);

    /* 超過 512 bytes 還沒有換行 */
    char big[600];
    memset(big, 'x', sizeof(big));
    linebuf_push(&lb, big, sizeof(big));
    CHECK(linebuf_pop(&lb, line, sizeof(line)) == -1);
}

static void test_parse_cmd(void)
{
    Cmd c;
    CHECK(parse_cmd("HELLO Alice", &c) == OK && c.type == CMD_HELLO && strcmp(c.name, "Alice") == 0);
    CHECK(parse_cmd("MOVE 1 2 3", &c) == OK && c.type == CMD_MOVE && c.unit == 1 && c.x == 2 && c.y == 3);
    CHECK(parse_cmd("SHOOT 1 5", &c) == OK && c.target == 5);
    CHECK(parse_cmd("  READY  ", &c) == OK && c.type == CMD_READY);
    CHECK(parse_cmd("JOIN_ROOM 42", &c) == OK && c.room_id == 42);

    CHECK(parse_cmd("", &c) == E_PARSE);
    CHECK(parse_cmd("FLY 1", &c) == E_PARSE);
    CHECK(parse_cmd("MOVE 1 2", &c) == E_PARSE);
    CHECK(parse_cmd("MOVE 1 2 3 4", &c) == E_PARSE);
    CHECK(parse_cmd("MOVE 1 x 3", &c) == E_PARSE);
    CHECK(parse_cmd("READY now", &c) == E_PARSE);
    CHECK(parse_cmd("HELLO bad-name", &c) == E_PARSE);
    CHECK(parse_cmd("HELLO aaaaaaaaaaaaaaaa", &c) == E_PARSE); /* 16 字太長 */
    CHECK(parse_cmd("move 1 2 3", &c) == E_PARSE);             /* 類型要全大寫 */
    CHECK(parse_cmd("RECONNECT 7 zz", &c) == E_PARSE);         /* token 要是十六進位 */

    /* fmt 後再 parse 要拿回同一個指令 */
    Cmd all[] = {
        {.type = CMD_HELLO, .name = "Bob"}, {.type = CMD_RECONNECT, .player_id = 7, .token = "00ff12ab"},
        {.type = CMD_CREATE_ROOM}, {.type = CMD_JOIN_ROOM, .room_id = 7},
        {.type = CMD_READY}, cmd(CMD_ACTIVATE, 3, 0, 0), cmd(CMD_MOVE, 3, 4, 5),
        cmd(CMD_SHOOT, 3, 6, 0), cmd(CMD_MELEE, 3, 5, 0), cmd(CMD_AIM, 1, 0, 0), cmd(CMD_HEAL, 2, 3, 0),
        cmd(CMD_MARK, 3, 7, 0), {.type = CMD_CHARGE, .unit = 0, .target = 4, .x = 4, .y = 2},
        cmd(CMD_END_ACTIVATION, 3, 0, 0), {.type = CMD_SYNC}, {.type = CMD_LEAVE}, {.type = CMD_PING},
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
        {.type = EV_ATTACK, .seq = 3, .unit = 2, .target = 5, .kind = ATK_SHOOT, .roll = 14, .roll2 = 3,
         .need = 11, .hit = 1, .dmg = 4},
        {.type = EV_ATTACK, .seq = 3, .unit = 0, .target = 5, .kind = ATK_MELEE, .roll = 2, .need = 6},
        {.type = EV_CHARGE, .seq = 3, .unit = 0, .target = 4, .kind = ATK_MELEE, .x = 4, .y = 2, .roll = 9,
         .need = 6, .hit = 1, .dmg = 8},
        {.type = EV_HEAL, .seq = 3, .unit = 2, .target = 3, .amount = 5},
        {.type = EV_AIM, .seq = 3, .unit = 1},
        {.type = EV_MARK, .seq = 3, .unit = 3, .target = 7},
        {.type = EV_END_ACT, .seq = 4, .unit = 6},
        {.type = EV_TIMEOUT, .seq = 4, .unit = 5},
        {.type = EV_ROUND, .seq = 5, .round = 1, .score0 = 2, .score1 = 0},
        {.type = EV_GAME_OVER, .seq = 6, .winner_seat = -1, .reason = OVER_ROUNDS},
    };
    for (size_t i = 0; i < sizeof(evs) / sizeof(evs[0]); i++) {
        char buf[PROTO_MAX_LINE];
        int n = fmt_event(buf, sizeof(buf), &evs[i]);
        CHECK(n > 0);
        buf[n - 1] = '\0';
        SrvMsg m;
        CHECK(parse_srv(buf, &m) == OK);
        CHECK(m.type == SM_EVENT);
        CHECK(memcmp(&m.ev, &evs[i], sizeof(Event)) == 0);
    }

    SrvMsg m;
    CHECK(parse_srv("WELCOME 3 a1b2c3d4", &m) == OK && m.player_id == 3 && strcmp(m.token, "a1b2c3d4") == 0);
    CHECK(parse_srv("WELCOME 3", &m) == E_PARSE);
    CHECK(parse_srv("WELCOME 3 not-hex", &m) == E_PARSE);
    CHECK(parse_srv("PLAYER_DISCONNECTED Bob 30", &m) == OK && m.type == SM_PLAYER_DISCONNECTED && m.seconds == 30);
    CHECK(parse_srv("PLAYER_BACK Bob", &m) == OK && m.type == SM_PLAYER_BACK);
    CHECK(parse_srv("TIMER 45 12", &m) == OK && m.type == SM_TIMER && m.limit == 45 && m.seconds == 12);
    CHECK(parse_srv("ROOM_JOINED 42 1", &m) == OK && m.room_id == 42 && m.seat == 1);
    CHECK(parse_srv("PLAYER_LEFT Bob disconnect", &m) == OK && strcmp(m.reason, "disconnect") == 0);
    CHECK(parse_srv("ERR NOT_YOUR_TURN wait", &m) == OK && m.err == E_NOT_YOUR_TURN);
    CHECK(parse_srv("PONG", &m) == OK && m.type == SM_PONG);
    CHECK(parse_srv("EV_MOVE 1 2", &m) == E_PARSE);
    CHECK(parse_srv("GAME_OVER 1 0 exploded", &m) == E_PARSE);
}

static void test_snapshot_roundtrip(void)
{
    Map map = test_map();
    GameState g;
    game_init(&g, &map);
    g.last_seq = 17;
    g.round = 2;
    g.turn_seat = 1;
    g.active_unit = 5;
    g.ap = 1;
    g.score[0] = 1;
    g.units[1].hp = -2;
    g.units[3].done = 1;
    g.units[6].marked = 1;
    g.moved = 1;
    g.aimed = 1;

    char buf[PROTO_MAX_LINE];
    int n = fmt_snapshot(buf, sizeof(buf), &g);
    CHECK(n > 0 && n < PROTO_MAX_LINE);
    buf[n - 1] = '\0';

    SrvMsg m;
    CHECK(parse_srv(buf, &m) == OK && m.type == SM_SNAPSHOT);
    m.snap.map = map; /* 地圖不在網路上傳，client 自己載入 */
    char again[PROTO_MAX_LINE];
    fmt_snapshot(again, sizeof(again), &m.snap);
    again[n - 1] = '\0';
    CHECK(strcmp(buf, again) == 0);
    CHECK(m.snap.last_seq == 17 && m.snap.units[1].hp == -2 && m.snap.units[6].marked && m.snap.aimed);
}

/* ---- server 對局狀態機 ---- */

static void test_match_errors_dont_change_state(void)
{
    Map map = test_map();
    int six = 6;
    Match m;
    match_start(&m, &map, roll_fixed, &six);
    EventList out;

    Match before = m;
    Cmd c = cmd(CMD_MOVE, 4, 6, 1);
    CHECK(match_command(&m, 1, &c, &out) == E_NOT_YOUR_TURN);
    CHECK(out.n == 0);
    CHECK(memcmp(&before, &m, sizeof(Match)) == 0);

    c = cmd(CMD_ACTIVATE, 0, 0, 0);
    CHECK(match_command(&m, 0, &c, &out) == OK);
    CHECK(out.n == 1 && out.ev[0].type == EV_ACTIVATE && out.ev[0].seq == 1);
}

static void test_match_wipeout(void)
{
    Map map = test_map();
    int twenty = 20;
    Match m;
    match_start(&m, &map, roll_fixed, &twenty); /* 每發都命中 */

    /* 席位 1 只留一個 1 血的隊員，站在 0 號射程內 */
    for (int u = 4; u < 8; u++)
        m.g.units[u].hp = 0;
    m.g.units[4].hp = 1;
    place(&m.g, 4, 2, 1);

    EventList out;
    Cmd c = cmd(CMD_ACTIVATE, 0, 0, 0);
    match_command(&m, 0, &c, &out);
    c = cmd(CMD_SHOOT, 0, 4, 0);
    CHECK(match_command(&m, 0, &c, &out) == OK);
    CHECK(out.n == 2);
    CHECK(out.ev[0].type == EV_ATTACK && out.ev[0].hit == 1 && out.ev[0].roll2 == 0);
    CHECK(out.ev[1].type == EV_GAME_OVER && out.ev[1].winner_seat == 0 &&
          out.ev[1].reason == OVER_WIPEOUT);
    CHECK(m.g.over);

    c = cmd(CMD_END_ACTIVATION, 0, 0, 0);
    CHECK(match_command(&m, 0, &c, &out) == E_BAD_STATE); /* 結束後一律拒絕 */
}

static void test_match_skills(void)
{
    Map map = test_map();
    int six = 6;
    Match m;
    EventList out;
    Cmd c;

    /* 瞄準後射擊：擲 10 過門檻 8，傷害 (1d6+2) x 2 = (6+2) x 2 */
    int ten = 10;
    match_start(&m, &map, roll_fixed, &ten);
    place(&m.g, 5, 5, 2); /* 平原，距離 5 */
    c = cmd(CMD_ACTIVATE, 1, 0, 0);
    match_command(&m, 0, &c, &out);
    c = cmd(CMD_AIM, 1, 0, 0);
    CHECK(match_command(&m, 0, &c, &out) == OK && out.ev[0].type == EV_AIM);
    c = cmd(CMD_SHOOT, 1, 5, 0);
    CHECK(match_command(&m, 0, &c, &out) == OK);
    CHECK(out.ev[0].need == 6 + 5 / 2 && out.ev[0].hit && out.ev[0].dmg == 16);
    CHECK(m.g.units[5].hp == 7 - 16);

    /* 被標記的目標：優勢，會擲第二顆 */
    match_start(&m, &map, roll_fixed, &six);
    place(&m.g, 4, 2, 1);
    m.g.units[4].marked = 1;
    c = cmd(CMD_ACTIVATE, 0, 0, 0);
    match_command(&m, 0, &c, &out);
    c = cmd(CMD_SHOOT, 0, 4, 0);
    CHECK(match_command(&m, 0, &c, &out) == OK && out.ev[0].roll2 == 6);

    /* 衝鋒：一則 EV_CHARGE，用完整次啟動 */
    match_start(&m, &map, roll_fixed, &six);
    place(&m.g, 4, 4, 3);
    c = cmd(CMD_ACTIVATE, 0, 0, 0);
    match_command(&m, 0, &c, &out);
    c = (Cmd){.type = CMD_CHARGE, .unit = 0, .target = 4, .x = 4, .y = 2};
    CHECK(match_command(&m, 0, &c, &out) == OK);
    CHECK(out.n == 1 && out.ev[0].type == EV_CHARGE && out.ev[0].hit && out.ev[0].dmg == 12);
    CHECK(m.g.active_unit == -1 && m.g.turn_seat == 1);

    /* 治療：回復 1d6+2，不超過上限 */
    match_start(&m, &map, roll_fixed, &six);
    place(&m.g, 3, 1, 4);
    m.g.units[3].hp = 1;
    c = cmd(CMD_ACTIVATE, 2, 0, 0);
    match_command(&m, 0, &c, &out);
    c = cmd(CMD_HEAL, 2, 3, 0);
    CHECK(match_command(&m, 0, &c, &out) == OK && out.ev[0].amount == 8);
    CHECK(m.g.units[3].hp == 8);
}

static void test_match_timeout(void)
{
    Map map = test_map();
    int six = 6;
    Match m;
    EventList out;
    match_start(&m, &map, roll_fixed, &six);
    match_timeout(&m, &out);
    CHECK(out.n == 1 && out.ev[0].type == EV_TIMEOUT && out.ev[0].unit == 0 && out.ev[0].seq == 1);

    /* 一直逾時到整回合結束：每一次都結束一名隊員，最後送回合結算 */
    int rounds = 0;
    for (int i = 0; i < 7; i++) {
        match_timeout(&m, &out);
        for (int k = 0; k < out.n; k++)
            rounds += out.ev[k].type == EV_ROUND;
    }
    CHECK(rounds == 1 && m.g.round == 2);
}

static void test_match_forfeit(void)
{
    Map map = test_map();
    int six = 6;
    Match m;
    match_start(&m, &map, roll_fixed, &six);
    EventList out;
    match_forfeit(&m, 1, OVER_DISCONNECT, &out);
    CHECK(out.n == 1 && out.ev[0].winner_seat == 0 && out.ev[0].reason == OVER_DISCONNECT);
    match_forfeit(&m, 0, OVER_SURRENDER, &out);
    CHECK(out.n == 0); /* 已經結束就不再送 */
}

static int event_counts[EV_GAME_OVER + 1]; /* 模擬對戰裡每種事件出現幾次 */

/* 兩個「client」只靠 server 送出的文字事件更新自己的狀態，每一步都要跟 server 一致 */
static int play_one_game(unsigned seed, int *wipeouts)
{
    Map map = test_map();
    unsigned dice_seed = seed * 7919u + 1;
    Match m;
    match_start(&m, &map, roll_rand_r, &dice_seed);

    GameState client[NUM_SEATS];
    for (int s = 0; s < NUM_SEATS; s++)
        client[s] = m.g; /* 開局快照 */

    unsigned agent_seed = seed;
    for (int step = 0; step < 1000 && !m.g.over; step++) {
        int seat = m.g.turn_seat;
        Cmd c = bot_pick(&client[seat], &agent_seed); /* client 用自己的狀態決定 */

        /* 經過文字協定送到 server */
        char line[PROTO_MAX_LINE];
        int n = fmt_cmd(line, sizeof(line), &c);
        line[n - 1] = '\0';
        Cmd got;
        if (parse_cmd(line, &got) != OK)
            return 0;

        EventList out;
        if (match_command(&m, seat, &got, &out) != OK)
            return 0; /* 合法的 client 不應該被拒絕 */

        for (int i = 0; i < out.n; i++) {
            event_counts[out.ev[i].type]++;
            n = fmt_event(line, sizeof(line), &out.ev[i]);
            line[n - 1] = '\0';
            for (int s = 0; s < NUM_SEATS; s++) {
                SrvMsg msg;
                if (parse_srv(line, &msg) != OK || msg.ev.seq != client[s].last_seq + 1)
                    return 0; /* 跳號 */
                apply_event(&client[s], &msg.ev);
            }
        }

        char want[PROTO_MAX_LINE], have[PROTO_MAX_LINE];
        fmt_snapshot(want, sizeof(want), &m.g);
        for (int s = 0; s < NUM_SEATS; s++) {
            fmt_snapshot(have, sizeof(have), &client[s]);
            if (strcmp(want, have) != 0 || client[s].over != m.g.over ||
                client[s].winner_seat != m.g.winner_seat)
                return 0;
        }
    }
    if (!m.g.over)
        return 0;
    if (m.g.round <= MAX_ROUNDS && !(seat_wiped_out(&m.g, 0) || seat_wiped_out(&m.g, 1)))
        return 0; /* 不是打滿回合也不是全滅就結束了 */
    if (seat_wiped_out(&m.g, 0) || seat_wiped_out(&m.g, 1))
        (*wipeouts)++;
    return 1;
}

static void test_full_games(void)
{
    const int games = 500;
    int ok = 0, wipeouts = 0;
    for (int i = 1; i <= games; i++)
        ok += play_one_game((unsigned)i, &wipeouts);
    CHECK(ok == games);
    printf("  模擬對戰：%d/%d 場兩邊狀態始終一致（全滅結束 %d 場，打滿回合 %d 場）\n", ok, games,
           wipeouts, ok - wipeouts);
    printf("  用到的動作：移動 %d、攻擊 %d、衝鋒 %d、瞄準 %d、治療 %d、標記 %d\n", event_counts[EV_MOVE],
           event_counts[EV_ATTACK], event_counts[EV_CHARGE], event_counts[EV_AIM], event_counts[EV_HEAL],
           event_counts[EV_MARK]);
    /* 每種技能都要真的被用到，不然那段規則等於沒被測到 */
    CHECK(event_counts[EV_CHARGE] > 0 && event_counts[EV_AIM] > 0 && event_counts[EV_HEAL] > 0 &&
          event_counts[EV_MARK] > 0);
}

int main(void)
{
    test_map_load();
    test_game_init();
    test_move();
    test_attack_rules();
    test_skills();
    test_turn_passing();
    test_timeout_rules();
    test_objectives();
    test_linebuf();
    test_parse_cmd();
    test_srv_roundtrip();
    test_snapshot_roundtrip();
    test_match_errors_dont_change_state();
    test_match_wipeout();
    test_match_skills();
    test_match_timeout();
    test_match_forfeit();
    test_full_games();

    if (failures) {
        fprintf(stderr, "%d / %d 個檢查失敗\n", failures, checks);
        return 1;
    }
    printf("全部通過（%d 個檢查）\n", checks);
    return 0;
}
