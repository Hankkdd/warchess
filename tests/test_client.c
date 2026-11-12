/* client 的測試：
 *   1. session 單獨測：送出前驗證、等待中不重複送、跳號與 ERR 會要求重新同步
 *   2. 用真的 client 程式碼（conn + session + app）對真的 server 打網路對戰
 * server 的 log 寫在 build/test_client.log。
 */
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>

#include "app.h"
#include "game.h"
#include "protocol.h"
#include "session.h"
#include "spawn.h"

static int failures = 0, checks = 0;
static Map map;

#define CHECK(cond)                                                                \
    do {                                                                           \
        checks++;                                                                  \
        if (!(cond)) {                                                             \
            fprintf(stderr, "%s:%d: CHECK 失敗：%s\n", __FILE__, __LINE__, #cond); \
            failures++;                                                            \
        }                                                                          \
    } while (0)

/* ---- 1. session 單獨測 ---- */

typedef struct {
    Cmd sent[32];
    int n;
} Capture;

static void capture(void *ctx, const Cmd *c)
{
    Capture *cap = ctx;
    if (cap->n < 32)
        cap->sent[cap->n++] = *c;
}

static Cmd last(const Capture *cap)
{
    return cap->sent[cap->n - 1];
}

/* 走到開戰：WELCOME → ROOM_JOINED → PLAYER_JOINED → SNAPSHOT */
static void start_session(Session *s, Capture *cap, int seat)
{
    memset(cap, 0, sizeof(*cap));
    session_init(s, &map, "Tester", capture, cap);
    session_start(s, 0);
    session_handle_line(s, "WELCOME 1 0a0b0c0d");
    char line[64];
    snprintf(line, sizeof(line), "ROOM_JOINED 1 %d", seat);
    session_handle_line(s, line);
    session_handle_line(s, "PLAYER_JOINED Rival");
    session_ready(s);

    GameState g;
    game_init(&g, &map, FAC_KINGDOM, FAC_KINGDOM);
    char snap[PROTO_MAX_LINE];
    int n = fmt_snapshot(snap, sizeof(snap), &g);
    snap[n - 1] = '\0';
    session_handle_line(s, snap);
}

static void test_session_flow(void)
{
    Session s;
    Capture cap;
    start_session(&s, &cap, 0);
    CHECK(cap.n == 2 && cap.sent[0].type == CMD_HELLO && cap.sent[1].type == CMD_READY);
    CHECK(s.phase == PH_PLAYING && s.seat == 0 && strcmp(s.opponent, "Rival") == 0);
    CHECK(session_my_turn(&s));

    /* 本地就擋掉：不送出 */
    CHECK(session_activate(&s, 8) == E_BAD_TARGET);
    CHECK(session_move(&s, 2, 4) == E_BAD_STATE);
    CHECK(cap.n == 2);

    /* 送出後在收到結果之前不能再操作 */
    CHECK(session_activate(&s, 0) == OK);
    CHECK(cap.n == 3 && last(&cap).type == CMD_ACTIVATE && last(&cap).unit == 0);
    CHECK(!session_my_turn(&s));
    CHECK(session_activate(&s, 1) != OK);
    CHECK(cap.n == 3);

    session_handle_line(&s, "EV_ACTIVATE 1 0");
    CHECK(session_can_act(&s));
    CHECK(session_move(&s, 2, 4) == OK);
    CHECK(last(&cap).type == CMD_MOVE && last(&cap).x == 2 && last(&cap).y == 4);
    session_handle_line(&s, "EV_MOVE 2 0 2 4");
    CHECK(s.g.units[0].x == 2 && s.g.move_left == 2);
    /* 技能：本地先驗（嘲諷要指自己），送出的是 SKILL unit slot x y */
    CHECK(session_skill(&s, 1, 5, 5) == E_BAD_TARGET);
    CHECK(session_skill(&s, 1, 2, 4) == OK);
    CHECK(last(&cap).type == CMD_SKILL && last(&cap).slot == 1 && last(&cap).x == 2 && last(&cap).y == 4);
    session_handle_line(&s, "EV_SKILL 3 0 1 2 4 0");
    CHECK(s.g.acted && s.g.units[0].cd[1] == SKILLS[SK_TAUNT].cooldown && session_can_act(&s));
    /* 技能後面還有效果沒到：先不能操作 */
    s.g.expect = 1;
    CHECK(!session_my_turn(&s));
    s.g.expect = 0;
    CHECK(session_end(&s) == OK);
    session_handle_line(&s, "EV_END_ACT 4 0");
    CHECK(!session_my_turn(&s)); /* 換對手 */
    CHECK(s.g.turn_seat == 1);
}

static void test_session_desync(void)
{
    Session s;
    Capture cap;
    start_session(&s, &cap, 1);
    int before = cap.n;

    /* 跳號：seq 1 之後直接來 3 → 送 SYNC，等快照期間的事件都丟掉 */
    session_handle_line(&s, "EV_ACTIVATE 1 0");
    session_handle_line(&s, "EV_MOVE 3 0 1 0");
    CHECK(cap.n == before + 1 && last(&cap).type == CMD_SYNC);
    CHECK(s.awaiting_sync);
    session_handle_line(&s, "EV_MOVE 4 0 1 0");
    CHECK(s.g.last_seq == 1);

    /* 快照到了：以快照為準，之後接著套用 */
    GameState g;
    game_init(&g, &map, FAC_KINGDOM, FAC_KINGDOM);
    g.last_seq = 4;
    g.turn_seat = 1;
    g.units[0].done = 1;
    char snap[PROTO_MAX_LINE];
    int n = fmt_snapshot(snap, sizeof(snap), &g);
    snap[n - 1] = '\0';
    session_handle_line(&s, snap);
    CHECK(!s.awaiting_sync && s.g.last_seq == 4 && session_my_turn(&s));
    session_handle_line(&s, "EV_MOVE 3 0 1 0"); /* 快照已經包含的舊事件，忽略 */
    CHECK(s.g.last_seq == 4);

    /* 對局中收到 ERR 也代表不同步 */
    CHECK(session_activate(&s, 8) == OK);
    session_handle_line(&s, "ERR NOT_YOUR_TURN rejected");
    CHECK(last(&cap).type == CMD_SYNC && !s.pending);
}

static void test_session_game_over(void)
{
    Session s;
    Capture cap;
    start_session(&s, &cap, 0);
    session_handle_line(&s, "PLAYER_LEFT Rival disconnect");
    session_handle_line(&s, "GAME_OVER 1 0 disconnect");
    CHECK(s.phase == PH_OVER && s.g.over && s.g.winner_seat == 0);
    CHECK(strstr(s.status, "你贏了") != NULL);
    CHECK(session_activate(&s, 0) == E_BAD_STATE);
    session_leave(&s);
    CHECK(s.phase == PH_LOBBY && last(&cap).type == CMD_LEAVE);
}

/* 對局中斷線 → 重連：送 RECONNECT，收到房間與快照後回到對局，事件紀錄保留 */
static void test_session_reconnect(void)
{
    Session s;
    Capture cap;
    start_session(&s, &cap, 0);
    session_handle_line(&s, "TIMER 45 30");
    int left = session_time_left(&s);
    CHECK(left >= 29 && left <= 30);
    CHECK(strcmp(s.token, "0a0b0c0d") == 0);

    CHECK(session_closed(&s) == 1);
    CHECK(s.phase == PH_RECONNECTING);
    CHECK(session_time_left(&s) == -1);
    session_reconnect_start(&s, 0);
    CHECK(last(&cap).type == CMD_RECONNECT && last(&cap).player_id == 1 &&
          strcmp(last(&cap).token, "0a0b0c0d") == 0);

    /* 舊連線還在：server 叫我們稍後再試 */
    session_handle_line(&s, "ERR BAD_STATE retry");
    CHECK(s.retry_reconnect && s.phase == PH_RECONNECTING);
    session_reconnect_start(&s, 0);

    int logs = s.log_n;
    session_handle_line(&s, "WELCOME 1 0a0b0c0d");
    session_handle_line(&s, "ROOM_JOINED 1 0");
    CHECK(s.phase == PH_RECONNECTING); /* 還沒拿到快照 */
    session_handle_line(&s, "PLAYER_JOINED Rival");
    GameState g;
    game_init(&g, &map, FAC_KINGDOM, FAC_KINGDOM);
    g.last_seq = 9;
    char snap[PROTO_MAX_LINE];
    int n = fmt_snapshot(snap, sizeof(snap), &g);
    snap[n - 1] = '\0';
    session_handle_line(&s, snap);
    CHECK(s.phase == PH_PLAYING && s.g.last_seq == 9 && s.log_n > logs);
    CHECK(strcmp(s.opponent, "Rival") == 0);

    /* 重連失敗：server 說沒有這個對局 */
    session_closed(&s);
    session_reconnect_start(&s, 0);
    session_handle_line(&s, "ERR NO_SUCH_ROOM no_session");
    CHECK(s.phase == PH_CLOSED);

    /* 大廳裡斷線不重連 */
    Session t;
    session_init(&t, &map, "T", capture, &cap);
    session_handle_line(&t, "WELCOME 2 00000001");
    CHECK(session_closed(&t) == 0 && t.phase == PH_CLOSED);
}

/* ---- 2. 真的 client 對真的 server ---- */

static void pump_until(App *a, App *b, int (*done)(App *, App *), int timeout_ms)
{
    long long end = now_ms() + timeout_ms;
    while (!done(a, b) && now_ms() < end) {
        app_pump(a);
        app_pump(b);
        struct timespec ts = {0, 1000000L};
        nanosleep(&ts, NULL);
    }
}

static int both_over(App *a, App *b)
{
    return (a->s.phase == PH_OVER || a->s.phase == PH_CLOSED) &&
           (b->s.phase == PH_OVER || b->s.phase == PH_CLOSED);
}

static int a_synced(App *a, App *b)
{
    (void)b;
    return !a->s.awaiting_sync;
}

static int both_playing(App *a, App *b)
{
    return a->s.phase == PH_PLAYING && b->s.phase == PH_PLAYING;
}

/* drop_at > 0：a 收到第 drop_at 則事件後，從 client 這邊把連線切掉，看它能不能自己重連回來打完 */
static int play_client_game(int port, unsigned seed, int drop_at)
{
    App a = {0}, b = {0};
    a.auto_create = 1;
    a.bot = b.bot = 1;
    a.auto_ready = b.auto_ready = 1;
    a.bot_seed = seed;
    b.bot_seed = seed * 13u + 7u;
    if (app_connect(&a, &map, "CliA", "127.0.0.1", port) != 0)
        return 0;

    /* 先讓 a 開好房，b 才知道房號 */
    long long end = now_ms() + 2000;
    while (a.s.phase != PH_ROOM && now_ms() < end)
        app_pump(&a);
    b.auto_join = a.s.room_id;
    if (app_connect(&b, &map, "CliB", "127.0.0.1", port) != 0)
        return 0;

    int dropped = 0, saw_reconnecting = 0;
    end = now_ms() + 20000;
    while (!both_over(&a, &b) && now_ms() < end) {
        app_pump(&a);
        app_pump(&b);
        if (drop_at > 0 && !dropped && a.s.phase == PH_PLAYING && a.s.g.last_seq >= (uint32_t)drop_at) {
            shutdown(a.conn.fd, SHUT_RDWR);
            dropped = 1;
        }
        saw_reconnecting |= a.s.phase == PH_RECONNECTING;
        struct timespec ts = {0, 1000000L};
        nanosleep(&ts, NULL);
    }
    int ok = a.s.phase == PH_OVER && b.s.phase == PH_OVER && a.s.g.winner_seat == b.s.g.winner_seat;
    if (drop_at > 0 && !(dropped && saw_reconnecting)) {
        fprintf(stderr, "  第 %u 局沒有真的斷線重連\n", seed);
        ok = 0;
    }

    char sa[PROTO_MAX_LINE], sb[PROTO_MAX_LINE], ss[PROTO_MAX_LINE];
    fmt_snapshot(sa, sizeof(sa), &a.s.g);
    fmt_snapshot(sb, sizeof(sb), &b.s.g);
    ok = ok && strcmp(sa, sb) == 0;

    /* 跟 server 要快照，換掉本地狀態之後應該一模一樣 */
    session_sync(&a.s);
    pump_until(&a, &b, a_synced, 2000);
    fmt_snapshot(ss, sizeof(ss), &a.s.g);
    ok = ok && strcmp(sa, ss) == 0;

    if (!ok)
        fprintf(stderr, "  第 %u 局不一致：\n    A %s    B %s    S %s", seed, sa, sb, ss);
    app_close(&a);
    app_close(&b);
    return ok;
}

/* 對局中一方直接斷線，另一方的 client 顯示獲勝 */
static void test_client_disconnect(int port)
{
    App a = {0}, b = {0};
    a.auto_create = 1;
    a.auto_ready = b.auto_ready = 1;
    CHECK(app_connect(&a, &map, "Stay", "127.0.0.1", port) == 0);
    long long end = now_ms() + 2000;
    while (a.s.phase != PH_ROOM && now_ms() < end)
        app_pump(&a);
    b.auto_join = a.s.room_id;
    CHECK(app_connect(&b, &map, "Quit", "127.0.0.1", port) == 0);
    pump_until(&a, &b, both_playing, 3000);
    CHECK(a.s.phase == PH_PLAYING);

    app_close(&b);
    end = now_ms() + 4000; /* 席位保留 1 秒，過期才判負 */
    while (a.s.phase != PH_OVER && now_ms() < end)
        app_pump(&a);
    CHECK(a.s.phase == PH_OVER && a.s.g.winner_seat == a.s.seat);
    app_close(&a);
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    if (map_load(&map, 1, "maps/map01.txt") != 0) {
        fprintf(stderr, "讀不到 maps/map01.txt，要在專案根目錄執行\n");
        return 1;
    }

    test_session_flow();
    test_session_desync();
    test_session_game_over();
    test_session_reconnect();

    int port;
    pid_t server = spawn_server(10, 45, 1, "build/test_client.log", &port); /* 斷線保留 1 秒 */
    const int games = 20;
    int ok = 0;
    for (int i = 1; i <= games; i++)
        ok += play_client_game(port, (unsigned)i * 101u, 0);
    CHECK(ok == games);
    printf("  client 對戰：%d/%d 場兩個 client 與 server 狀態一致\n", ok, games);
    const int drops = 5;
    ok = 0;
    for (int i = 1; i <= drops; i++)
        ok += play_client_game(port, (unsigned)i * 977u, 5 + i * 7);
    CHECK(ok == drops);
    printf("  斷線重連：%d/%d 場中途切斷連線、自動重連後打完，狀態仍一致\n", ok, drops);
    test_client_disconnect(port);
    CHECK(stop_server(server));

    if (failures) {
        fprintf(stderr, "%d / %d 個檢查失敗（server log 在 build/test_client.log）\n", failures, checks);
        return 1;
    }
    printf("全部通過（%d 個檢查）\n", checks);
    return 0;
}
