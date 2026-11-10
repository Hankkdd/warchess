/* 規則模組、協定、server 對局狀態機的單元測試，不需要網路。make test 執行。 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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
static int roll_fixed(void *ctx) { return *(int *)ctx; }

static Event ev_of(EventType t, int unit) { return (Event){.type = t, .unit = unit}; }

static Cmd cmd(CmdType t, int unit, int a, int b)
{
    Cmd c = {.type = t, .unit = unit};
    if (t == CMD_MOVE) {
        c.x = a;
        c.y = b;
    } else if (t == CMD_SHOOT) {
        c.target = a;
    }
    return c;
}

/* ---- 規則 ---- */

static void test_map_load(void)
{
    Map m = test_map();
    CHECK(m.id == 1);
    CHECK(m.tiles[1][2] == TILE_BLOCKED);
    CHECK(m.tiles[0][0] == TILE_PLAIN);
    Map bad;
    CHECK(map_load(&bad, 9, "maps/no_such_map.txt") != 0);
}

static void test_game_init(void)
{
    Map m = test_map();
    GameState g;
    game_init(&g, &m);
    CHECK(g.round == 1);
    CHECK(g.active_unit == -1);
    CHECK(g.units[3].owner_seat == 0);
    CHECK(g.units[4].owner_seat == 1);
    CHECK(g.units[0].x == 0 && g.units[0].y == 1);
    CHECK(g.units[7].x == 7 && g.units[7].y == 4);
    CHECK(g.units[0].type == UNIT_ASSAULT && g.units[2].type == UNIT_SNIPER);
    CHECK(g.units[2].hp == UNIT_STATS[UNIT_SNIPER].max_hp);
}

static void test_validate(void)
{
    Map m = test_map();
    GameState g;
    game_init(&g, &m);

    CHECK(validate_activate(&g, 1, 4) == E_NOT_YOUR_TURN);
    CHECK(validate_activate(&g, 0, 4) == E_BAD_TARGET); /* 不是自己的隊員 */
    CHECK(validate_activate(&g, 0, 9) == E_BAD_TARGET);
    CHECK(validate_move(&g, 0, 0, 1, 1) == E_BAD_STATE); /* 還沒啟動 */
    CHECK(validate_activate(&g, 0, 0) == OK);

    Event a = ev_of(EV_ACTIVATE, 0);
    apply_event(&g, &a);
    CHECK(validate_activate(&g, 0, 1) == E_BAD_STATE); /* 已經有人在啟動 */
    CHECK(validate_move(&g, 0, 1, 1, 2) == E_BAD_STATE); /* 不是啟動中的那位 */
    CHECK(validate_move(&g, 0, 0, 2, 1) == E_OUT_OF_RANGE); /* 一次只能走 1 格 */
    CHECK(validate_move(&g, 0, 0, 1, 2) == E_OUT_OF_RANGE); /* 不能斜走 */
    CHECK(validate_move(&g, 0, 0, 0, 2) == E_BLOCKED);      /* 有隊友 */
    CHECK(validate_move(&g, 0, 0, -1, 1) == E_OUT_OF_RANGE);
    CHECK(validate_move(&g, 0, 0, 1, 1) == OK);
    CHECK(validate_shoot(&g, 0, 0, 1) == E_BAD_TARGET);       /* 自己人 */
    CHECK(validate_shoot(&g, 0, 0, 4) == E_OUT_OF_RANGE);     /* 距離 7 > 3 */
    CHECK(validate_end(&g, 1, 0) == E_NOT_YOUR_TURN);
    CHECK(validate_end(&g, 0, 0) == OK);

    /* 走到 (1,1) 之後，(2,1) 是不可通行格 */
    Event mv = {.type = EV_MOVE, .unit = 0, .x = 1, .y = 1};
    apply_event(&g, &mv);
    CHECK(g.ap == 1);
    CHECK(validate_move(&g, 0, 0, 2, 1) == E_BLOCKED);
}

static void test_turn_passing(void)
{
    Map m = test_map();
    GameState g;
    game_init(&g, &m);

    Event e = ev_of(EV_ACTIVATE, 0);
    apply_event(&g, &e);
    e = (Event){.type = EV_MOVE, .unit = 0, .x = 1, .y = 1};
    apply_event(&g, &e);
    e = (Event){.type = EV_MOVE, .unit = 0, .x = 1, .y = 0};
    apply_event(&g, &e);
    CHECK(g.active_unit == -1); /* 行動點用完自動結束 */
    CHECK(g.units[0].done == 1);
    CHECK(g.turn_seat == 1);

    /* 席位 1 的隊員全部行動完，之後席位 0 連續啟動 */
    for (int u = 4; u < 8; u++) {
        g.turn_seat = 1;
        e = ev_of(EV_ACTIVATE, u);
        apply_event(&g, &e);
        e = ev_of(EV_END_ACT, u);
        apply_event(&g, &e);
    }
    CHECK(g.turn_seat == 0);
    e = ev_of(EV_ACTIVATE, 1);
    apply_event(&g, &e);
    e = ev_of(EV_END_ACT, 1);
    apply_event(&g, &e);
    CHECK(g.turn_seat == 0); /* 對方沒有可啟動的，同一方繼續 */
    CHECK(!game_round_over(&g));
}

static void test_shot_need(void)
{
    Map m = test_map();
    GameState g;
    game_init(&g, &m);
    g.units[0].x = 3; /* 突擊 (3,1) 對 (7,1) 距離 4 */
    CHECK(shot_need(&g, 0, 4) == 6 + 2 * 4);
    g.units[2].x = 1; /* 狙擊 (1,3) 對 (7,3) 距離 6 */
    CHECK(shot_need(&g, 2, 6) == 6 + 1 * 6);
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

    /* fmt 後再 parse 要拿回同一個指令 */
    Cmd all[] = {
        {.type = CMD_HELLO, .name = "Bob"}, {.type = CMD_CREATE_ROOM}, {.type = CMD_JOIN_ROOM, .room_id = 7},
        {.type = CMD_READY}, cmd(CMD_ACTIVATE, 3, 0, 0), cmd(CMD_MOVE, 3, 4, 5),
        cmd(CMD_SHOOT, 3, 6, 0), cmd(CMD_END_ACTIVATION, 3, 0, 0), {.type = CMD_SYNC},
        {.type = CMD_LEAVE}, {.type = CMD_PING},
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
        {.type = EV_SHOT, .seq = 3, .unit = 2, .target = 5, .roll = 14, .need = 11, .hit = 1, .dmg = 4},
        {.type = EV_END_ACT, .seq = 4, .unit = 6},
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
    CHECK(parse_srv("WELCOME 3", &m) == OK && m.player_id == 3);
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
    CHECK(m.snap.last_seq == 17 && m.snap.units[1].hp == -2);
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

    /* 把席位 1 只留一個 1 血的隊員在 (1,1)，席位 0 的 0 號在 (0,1) 旁邊 */
    for (int u = 4; u < 8; u++)
        m.g.units[u].hp = 0;
    m.g.units[4].hp = 1;
    m.g.units[4].x = 1;
    m.g.units[4].y = 1;

    EventList out;
    Cmd c = cmd(CMD_ACTIVATE, 0, 0, 0);
    match_command(&m, 0, &c, &out);
    c = cmd(CMD_SHOOT, 0, 4, 0);
    CHECK(match_command(&m, 0, &c, &out) == OK);
    CHECK(out.n == 2);
    CHECK(out.ev[0].type == EV_SHOT && out.ev[0].hit == 1);
    CHECK(out.ev[1].type == EV_GAME_OVER && out.ev[1].winner_seat == 0 &&
          out.ev[1].reason == OVER_WIPEOUT);
    CHECK(m.g.over);

    c = cmd(CMD_END_ACTIVATION, 0, 0, 0);
    CHECK(match_command(&m, 0, &c, &out) == E_BAD_STATE); /* 結束後一律拒絕 */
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

/* 隨機但合法的玩家：能射就射，不能射就往最近的敵人走，走不了就結束 */
static Cmd pick_command(const GameState *g, unsigned *seed)
{
    int seat = g->turn_seat;
    if (g->active_unit == -1) {
        int choices[UNITS_PER_SEAT], n = 0;
        for (int u = seat * UNITS_PER_SEAT; u < (seat + 1) * UNITS_PER_SEAT; u++)
            if (validate_activate(g, seat, u) == OK)
                choices[n++] = u;
        return cmd(CMD_ACTIVATE, choices[rand_r(seed) % n], 0, 0);
    }

    int me = g->active_unit;
    for (int t = 0; t < NUM_UNITS; t++)
        if (validate_shoot(g, seat, me, t) == OK)
            return cmd(CMD_SHOOT, me, t, 0);

    const Unit *u = &g->units[me];
    int best = -1, best_d = 1000;
    static const int dx[] = {1, -1, 0, 0}, dy[] = {0, 0, 1, -1};
    int start = rand_r(seed) % 4;
    for (int k = 0; k < 4; k++) {
        int i = (start + k) % 4;
        int nx = u->x + dx[i], ny = u->y + dy[i];
        if (validate_move(g, seat, me, nx, ny) != OK)
            continue;
        for (int t = 0; t < NUM_UNITS; t++) {
            if (seat_of_unit(t) == seat || !unit_alive(&g->units[t]))
                continue;
            int d = distance(nx, ny, g->units[t].x, g->units[t].y);
            if (d < best_d) {
                best_d = d;
                best = i;
            }
        }
    }
    if (best >= 0 && rand_r(seed) % 8 != 0)
        return cmd(CMD_MOVE, me, u->x + dx[best], u->y + dy[best]);
    return cmd(CMD_END_ACTIVATION, me, 0, 0);
}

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
        Cmd c = pick_command(&client[seat], &agent_seed); /* client 用自己的狀態決定 */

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
}

int main(void)
{
    test_map_load();
    test_game_init();
    test_validate();
    test_turn_passing();
    test_shot_need();
    test_linebuf();
    test_parse_cmd();
    test_srv_roundtrip();
    test_snapshot_roundtrip();
    test_match_errors_dont_change_state();
    test_match_wipeout();
    test_match_forfeit();
    test_full_games();

    if (failures) {
        fprintf(stderr, "%d / %d 個檢查失敗\n", failures, checks);
        return 1;
    }
    printf("全部通過（%d 個檢查）\n", checks);
    return 0;
}
