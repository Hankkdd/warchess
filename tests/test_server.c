/* server 的整合測試：真的啟動 bin/server，用 TCP 連線跑設計文件裡的驗收情境。
 * make test 會先編好 bin/server 再跑這個。server 的 log 寫在 build/test_server.log。
 */
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "bot.h"
#include "game.h"
#include "protocol.h"
#include "spawn.h"

#define HEARTBEAT 2  /* 測試時把心跳逾時調短 */
#define TURN_LIMIT 3 /* 回合限時 */
#define GRACE 2      /* 斷線保留席位 */

static int failures = 0, checks = 0;
static int port;
static Map map;

#define CHECK(cond)                                                                \
    do {                                                                           \
        checks++;                                                                  \
        if (!(cond)) {                                                             \
            fprintf(stderr, "%s:%d: CHECK 失敗：%s\n", __FILE__, __LINE__, #cond); \
            failures++;                                                            \
        }                                                                          \
    } while (0)

static void sleep_ms(int ms)
{
    struct timespec ts = {ms / 1000, (ms % 1000) * 1000000L};
    nanosleep(&ts, NULL);
}

/* ---- 測試用的連線 ---- */

typedef struct {
    int fd;
    LineBuf lb;
    GameState g;
    int seat;
    int room;
    int id;
    char token[PROTO_TOKEN_LEN];
} TC;

static int skip_pong = 1;    /* 等待時會一直送 PING，收到的 PONG 預設略過 */
static int skip_faction = 1; /* 進房時會收到雙方陣營的 FACTION 和模式 MODE，預設略過（專門的測試會打開） */

static int tc_open(TC *t)
{
    memset(t, 0, sizeof(*t));
    t->fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a = {0};
    a.sin_family = AF_INET;
    a.sin_port = htons((uint16_t)port);
    inet_pton(AF_INET, "127.0.0.1", &a.sin_addr);
    if (connect(t->fd, (struct sockaddr *)&a, sizeof(a)) != 0) {
        close(t->fd);
        return 0;
    }
    int one = 1;
    setsockopt(t->fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    linebuf_init(&t->lb);
    return 1;
}

static void tc_close(TC *t)
{
    if (t->fd >= 0)
        close(t->fd);
    t->fd = -1;
}

static void tc_raw(TC *t, const char *s, size_t n)
{
    if (send(t->fd, s, n, MSG_NOSIGNAL) < 0)
        perror("send");
}

/* 送一行，自動補 '\n' */
static void tc_send(TC *t, const char *fmt, ...)
{
    char buf[PROTO_MAX_LINE + 2];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf) - 1, fmt, ap);
    va_end(ap);
    buf[n++] = '\n';
    tc_raw(t, buf, (size_t)n);
}

/* 收一行：1 收到、0 逾時、-1 連線關閉 */
static int tc_recv(TC *t, char *line, int timeout_ms)
{
    for (;;) {
        int r = linebuf_pop(&t->lb, line, PROTO_MAX_LINE);
        if (r == 1 && skip_pong && strcmp(line, "PONG") == 0)
            continue;
        if (r == 1 && skip_faction && (strncmp(line, "FACTION ", 8) == 0 || strncmp(line, "MODE ", 5) == 0))
            continue;
        if (r == 1)
            return 1;
        struct pollfd p = {.fd = t->fd, .events = POLLIN};
        if (poll(&p, 1, timeout_ms) <= 0)
            return 0;
        char chunk[PROTO_MAX_LINE];
        ssize_t n = recv(t->fd, chunk, sizeof(chunk), 0);
        if (n <= 0)
            return -1;
        linebuf_push(&t->lb, chunk, (size_t)n);
    }
}

/* 下一行必須以 prefix 開頭 */
static int tc_expect(TC *t, const char *prefix, char *out)
{
    char line[PROTO_MAX_LINE];
    int r = tc_recv(t, line, 2000);
    if (r != 1) {
        fprintf(stderr, "  期待「%s」，但%s\n", prefix, r == 0 ? "逾時" : "連線被關閉");
        return 0;
    }
    if (strncmp(line, prefix, strlen(prefix)) != 0) {
        fprintf(stderr, "  期待「%s」，收到「%s」\n", prefix, line);
        return 0;
    }
    if (out)
        strcpy(out, line);
    return 1;
}

/* 等比較久（例如逾時、保留席位過期）：期間每 0.7 秒幫 t 和 also 送 PING 免得被心跳斷線，
 * 不相干的訊息略過，直到收到以 prefix 開頭的那一行 */
static int tc_wait_for(TC *t, const char *prefix, char *out, int ms, TC *also)
{
    long long waited = 0;
    while (waited < ms) {
        tc_send(t, "PING");
        if (also && also->fd >= 0)
            tc_send(also, "PING");
        char line[PROTO_MAX_LINE];
        int r;
        long long slice = 0;
        while (slice < 700 && (r = tc_recv(t, line, 100)) != -1) {
            slice += 100;
            if (r == 1 && strncmp(line, prefix, strlen(prefix)) == 0) {
                if (out)
                    strcpy(out, line);
                return 1;
            }
        }
        if (r == -1)
            break;
        waited += slice;
    }
    fprintf(stderr, "  等了 %d ms 沒有收到「%s」\n", ms, prefix);
    return 0;
}

/* 2 秒內沒有收到任何東西 */
static int tc_quiet(TC *t, int ms)
{
    char line[PROTO_MAX_LINE];
    int r = tc_recv(t, line, ms);
    if (r == 1)
        fprintf(stderr, "  不該收到「%s」\n", line);
    return r == 0;
}

static int tc_hello(TC *t, const char *name)
{
    if (!tc_open(t))
        return 0;
    tc_send(t, "HELLO %s", name);
    char line[PROTO_MAX_LINE];
    if (!tc_expect(t, "WELCOME ", line))
        return 0;
    return sscanf(line, "WELCOME %d %15s", &t->id, t->token) == 2;
}

/* 開一間房讓 a、b 進去並開戰，兩人都拿到開局快照 */
static int setup_game(TC *a, TC *b, const char *na, const char *nb)
{
    char line[PROTO_MAX_LINE];
    if (!tc_hello(a, na) || !tc_hello(b, nb))
        return 0;
    tc_send(a, "CREATE_ROOM");
    if (!tc_expect(a, "ROOM_JOINED ", line))
        return 0;
    sscanf(line, "ROOM_JOINED %d %d", &a->room, &a->seat);
    tc_send(b, "JOIN_ROOM %d", a->room);
    if (!tc_expect(b, "ROOM_JOINED ", line))
        return 0;
    sscanf(line, "ROOM_JOINED %d %d", &b->room, &b->seat);
    if (!tc_expect(a, "PLAYER_JOINED ", NULL) || !tc_expect(b, "PLAYER_JOINED ", NULL))
        return 0;
    tc_send(a, "READY");
    tc_send(b, "READY");
    TC *both[] = {a, b};
    for (int i = 0; i < 2; i++) {
        if (!tc_expect(both[i], "SNAPSHOT ", line))
            return 0;
        SrvMsg m;
        if (parse_srv(line, &m) != OK)
            return 0;
        both[i]->g = m.snap;
        both[i]->g.map = map;
        if (!tc_expect(both[i], "TIMER 3 ", NULL)) /* 開戰時就告訴兩邊限時 */
            return 0;
    }
    return 1;
}

/* ---- 情境 ---- */

/* 驗收 1、2：進房、開戰；不是自己的回合送指令收到 ERR；半行也能拼回 */
static void test_lobby_and_turns(void)
{
    TC a, b;
    char line[PROTO_MAX_LINE];
    CHECK(setup_game(&a, &b, "Alice", "Bob"));
    CHECK(a.seat == 0 && b.seat == 1 && a.room == b.room);

    tc_send(&b, "ACTIVATE 8");
    CHECK(tc_expect(&b, "ERR NOT_YOUR_TURN", NULL));
    tc_send(&a, "ACTIVATE 8");
    CHECK(tc_expect(&a, "ERR BAD_TARGET", NULL)); /* 對方的隊員 */

    /* 一則訊息分兩次送 */
    tc_raw(&a, "ACTI", 4);
    sleep_ms(100);
    tc_raw(&a, "VATE 0\n", 7);
    CHECK(tc_expect(&a, "EV_ACTIVATE 1 0", NULL));
    CHECK(tc_expect(&b, "EV_ACTIVATE 1 0", NULL));

    /* 一次送兩則 */
    tc_raw(&a, "MOVE 0 2 4\nMOVE 0 2 3\n", 22);
    CHECK(tc_expect(&a, "EV_MOVE 2 0 2 4", NULL));
    CHECK(tc_expect(&a, "EV_MOVE 3 0 2 3", NULL));
    CHECK(tc_expect(&b, "EV_MOVE 2 0 2 4", NULL));
    CHECK(tc_expect(&b, "EV_MOVE 3 0 2 3", line));

    tc_send(&a, "SYNC");
    CHECK(tc_expect(&a, "SNAPSHOT 3 1 1 0 0 1 0", NULL)); /* 劍士還在啟動中：還能走 1、還沒動作 */
    CHECK(tc_expect(&a, "TIMER 3 ", NULL));
    tc_close(&a);
    tc_close(&b);
}

/* 驗收 3、4：兩個 bot 透過 server 打完一場，每一步兩邊狀態都要一致 */
static int play_net_game(unsigned seed)
{
    TC a, b;
    if (!setup_game(&a, &b, "BotA", "BotB"))
        return 0;
    TC *by_seat[2] = {a.seat == 0 ? &a : &b, a.seat == 0 ? &b : &a};
    int ok = 1;

    for (int step = 0; step < 1000 && ok && !a.g.over; step++) {
        TC *me = by_seat[a.g.turn_seat];
        Cmd c = bot_pick(&me->g, &seed);
        char buf[PROTO_MAX_LINE];
        tc_raw(me, buf, (size_t)fmt_cmd(buf, sizeof(buf), &c));

        TC *both[] = {&a, &b};
        for (int i = 0; i < 2 && ok; i++) {
            TC *t = both[i];
            do {
                char line[PROTO_MAX_LINE];
                SrvMsg m;
                if (tc_recv(t, line, 2000) != 1 || parse_srv(line, &m) != OK ||
                    m.type != SM_EVENT || m.ev.seq != t->g.last_seq + 1) {
                    fprintf(stderr, "  第 %d 步收到不對的訊息：%s\n", step, line);
                    ok = 0;
                    break;
                }
                apply_event(&t->g, &m.ev);
            } while (bot_waiting_for_server(&t->g));
        }
    }

    ok = ok && a.g.over && b.g.over && a.g.winner_seat == b.g.winner_seat;

    /* 結束後跟 server 要一份快照，跟自己算的比 */
    char line[PROTO_MAX_LINE], mine[PROTO_MAX_LINE];
    tc_send(&a, "SYNC");
    ok = ok && tc_expect(&a, "SNAPSHOT ", line);
    fmt_snapshot(mine, sizeof(mine), &a.g);
    mine[strlen(mine) - 1] = '\0';
    ok = ok && strcmp(line, mine) == 0;

    tc_send(&a, "MOVE 0 2 4");
    ok = ok && tc_expect(&a, "ERR BAD_STATE", NULL); /* 對局結束後一律拒絕 */
    tc_close(&a);
    tc_close(&b);
    return ok;
}

static void test_full_games(void)
{
    const int games = 20;
    int ok = 0;
    for (int i = 1; i <= games; i++)
        ok += play_net_game((unsigned)i * 31u);
    CHECK(ok == games);
    printf("  網路對戰：%d/%d 場兩邊狀態始終一致，結束後 SYNC 的快照也相同\n", ok, games);
}

/* 驗收 5：對局中斷線，席位保留 GRACE 秒；沒回來就判負 */
static void test_disconnect(void)
{
    TC a, b;
    CHECK(setup_game(&a, &b, "Carol", "Dave"));
    tc_close(&b);
    CHECK(tc_expect(&a, "PLAYER_DISCONNECTED Dave 2", NULL));
    CHECK(tc_wait_for(&a, "PLAYER_LEFT Dave disconnect", NULL, 4000, NULL));
    CHECK(tc_expect(&a, "GAME_OVER ", NULL));
    tc_send(&a, "ACTIVATE 0");
    CHECK(tc_wait_for(&a, "ERR BAD_STATE", NULL, 2000, NULL));
    tc_send(&a, "LEAVE");
    tc_send(&a, "CREATE_ROOM"); /* 回到大廳後可以再開房 */
    CHECK(tc_wait_for(&a, "ROOM_JOINED ", NULL, 2000, NULL));
    tc_close(&a);
}

/* 斷線後帶 id 和 token 重連：回到原本的對局，對手收到通知；token 錯的不行 */
static void test_reconnect(void)
{
    TC a, b, b2, b3;
    char line[PROTO_MAX_LINE];
    CHECK(setup_game(&a, &b, "Gina", "Hal"));
    int id = b.id;
    char token[PROTO_TOKEN_LEN];
    strcpy(token, b.token);
    tc_close(&b);
    CHECK(tc_expect(&a, "PLAYER_DISCONNECTED Hal 2", NULL));

    CHECK(tc_open(&b2));
    tc_send(&b2, "RECONNECT %d %s", id, strcmp(token, "deadbeef") ? "deadbeef" : "beefdead");
    CHECK(tc_expect(&b2, "ERR NO_SUCH_ROOM", NULL));
    tc_send(&b2, "RECONNECT %d %s", id, token);
    snprintf(line, sizeof(line), "WELCOME %d %s", id, token);
    CHECK(tc_expect(&b2, line, NULL));
    CHECK(tc_expect(&b2, "ROOM_JOINED ", NULL));
    CHECK(tc_expect(&b2, "PLAYER_JOINED Gina", NULL));
    CHECK(tc_expect(&b2, "SNAPSHOT 0 ", NULL));
    CHECK(tc_expect(&b2, "TIMER 3 ", NULL));
    CHECK(tc_expect(&a, "PLAYER_BACK Hal", NULL));

    /* 對局繼續，重連的人也收得到事件 */
    tc_send(&a, "ACTIVATE 0");
    CHECK(tc_expect(&a, "EV_ACTIVATE 1 0", NULL));
    CHECK(tc_expect(&b2, "EV_ACTIVATE 1 0", NULL));

    /* 舊連線還在就用同一組 id 重連：踢掉舊的、請新的稍後再試 */
    CHECK(tc_open(&b3));
    tc_send(&b3, "RECONNECT %d %s", id, token);
    CHECK(tc_expect(&b3, "ERR BAD_STATE retry", NULL));
    CHECK(tc_recv(&b2, line, 2000) == -1);
    CHECK(tc_expect(&a, "PLAYER_DISCONNECTED Hal", NULL));
    tc_send(&b3, "RECONNECT %d %s", id, token);
    CHECK(tc_expect(&b3, "WELCOME ", NULL));
    CHECK(tc_expect(&b3, "ROOM_JOINED ", NULL));
    CHECK(tc_expect(&b3, "PLAYER_JOINED Gina", NULL));
    CHECK(tc_expect(&b3, "SNAPSHOT 1 1 1 0 0 3 0", NULL)); /* 局面還在：0 號啟動中、還能走 3 */
    CHECK(tc_expect(&b3, "TIMER 3 ", NULL));
    CHECK(tc_expect(&a, "PLAYER_BACK Hal", NULL));
    tc_close(&a);
    tc_close(&b2);
    tc_close(&b3);
}

/* 選陣營：雙方都收到通知，開戰時用選好的陣營 */
static void test_pick_faction(void)
{
    TC a, b;
    char line[PROTO_MAX_LINE];
    skip_faction = 0;
    CHECK(tc_hello(&a, "Kim") && tc_hello(&b, "Lee"));
    tc_send(&a, "CREATE_ROOM");
    CHECK(tc_expect(&a, "ROOM_JOINED ", line));
    int room;
    sscanf(line, "ROOM_JOINED %d", &room);
    CHECK(tc_expect(&a, "FACTION 0 KINGDOM", NULL));
    CHECK(tc_expect(&a, "FACTION 1 KINGDOM", NULL));
    CHECK(tc_expect(&a, "MODE DECAP", NULL));
    tc_send(&b, "JOIN_ROOM %d", room);
    CHECK(tc_expect(&b, "ROOM_JOINED ", NULL));
    CHECK(tc_expect(&b, "PLAYER_JOINED Kim", NULL));
    CHECK(tc_expect(&a, "PLAYER_JOINED Lee", NULL));
    CHECK(tc_expect(&b, "FACTION 0 KINGDOM", NULL));
    CHECK(tc_expect(&b, "FACTION 1 KINGDOM", NULL));
    CHECK(tc_expect(&b, "MODE DECAP", NULL));
    tc_send(&b, "PICK_FACTION GREENSKIN");
    CHECK(tc_expect(&a, "FACTION 1 GREENSKIN", NULL));
    CHECK(tc_expect(&b, "FACTION 1 GREENSKIN", NULL));
    tc_send(&a, "PICK_FACTION PLAGUE");
    CHECK(tc_expect(&a, "FACTION 0 PLAGUE", NULL));
    CHECK(tc_expect(&b, "FACTION 0 PLAGUE", NULL));
    tc_send(&b, "PICK_MODE WIPE"); /* 任一方都可以改模式 */
    CHECK(tc_expect(&a, "MODE WIPE", NULL));
    CHECK(tc_expect(&b, "MODE WIPE", NULL));
    tc_send(&a, "READY");
    tc_send(&b, "READY");
    CHECK(tc_expect(&a, "SNAPSHOT ", line));
    CHECK(strstr(line, " PLAGUE GREENSKIN ") != NULL);
    tc_send(&a, "PICK_FACTION DWARF");
    CHECK(tc_wait_for(&a, "ERR BAD_STATE", NULL, 2000, NULL)); /* 開戰後不能換 */
    skip_faction = 1;
    tc_close(&a);
    tc_close(&b);
}

/* 對電腦：bot 由 server 負責，真人這邊也用 bot 邏輯下，打完一整局 */
static void test_vs_ai(void)
{
    TC a;
    char line[PROTO_MAX_LINE];
    CHECK(tc_hello(&a, "Solo"));
    tc_send(&a, "CREATE_AI_ROOM");
    CHECK(tc_expect(&a, "ROOM_JOINED ", NULL));
    CHECK(tc_expect(&a, "PLAYER_JOINED Bot", NULL));
    tc_send(&a, "READY");
    CHECK(tc_expect(&a, "SNAPSHOT ", line));
    SrvMsg m;
    CHECK(parse_srv(line, &m) == OK);
    a.g = m.snap;
    a.g.map = map;
    CHECK(tc_expect(&a, "TIMER ", NULL));

    unsigned seed = 4242;
    int sent = 0, bot_events = 0, ok = 1;
    for (int step = 0; step < 2000 && ok && !a.g.over; step++) {
        if (!sent && a.g.turn_seat == 0 && !bot_waiting_for_server(&a.g)) {
            Cmd c = bot_pick(&a.g, &seed);
            char buf[PROTO_MAX_LINE];
            tc_raw(&a, buf, (size_t)fmt_cmd(buf, sizeof(buf), &c));
            sent = 1;
        }
        if (tc_recv(&a, line, 3000) != 1 || parse_srv(line, &m) != OK || m.type != SM_EVENT ||
            m.ev.seq != a.g.last_seq + 1) {
            fprintf(stderr, "  對電腦：第 %d 步收到不對的訊息：%s\n", step, line);
            ok = 0;
            break;
        }
        if (m.ev.type != EV_ROUND && m.ev.type != EV_GAME_OVER && seat_of_unit(m.ev.unit) == 1)
            bot_events++;
        apply_event(&a.g, &m.ev);
        sent = 0;
    }
    CHECK(ok && a.g.over);
    CHECK(bot_events > 10); /* bot 真的有在下 */
    char mine[PROTO_MAX_LINE];
    tc_send(&a, "SYNC");
    CHECK(tc_expect(&a, "SNAPSHOT ", line));
    fmt_snapshot(mine, sizeof(mine), &a.g);
    mine[strlen(mine) - 1] = '\0';
    CHECK(strcmp(line, mine) == 0);
    printf("  對電腦：打完一局，bot 動了 %d 次，結束後快照一致\n", bot_events);

    /* 對電腦的房別人不能加入 */
    TC b;
    CHECK(tc_hello(&b, "Intruder"));
    tc_send(&b, "JOIN_ROOM %d", 0);
    tc_close(&a);
    tc_close(&b);
}

/* 回合限時：沒動作就由 server 自動結束 */
static void test_turn_timeout(void)
{
    TC a, b;
    CHECK(setup_game(&a, &b, "Ivy", "Jack"));
    CHECK(tc_wait_for(&a, "EV_TIMEOUT 1 0", NULL, 5000, &b)); /* 還沒選人：0 號算行動過 */
    CHECK(tc_wait_for(&b, "EV_TIMEOUT 1 0", NULL, 1000, NULL));
    tc_send(&b, "ACTIVATE 8");
    CHECK(tc_wait_for(&b, "EV_ACTIVATE 2 8", NULL, 1000, NULL));
    CHECK(tc_wait_for(&b, "EV_TIMEOUT 3 8", NULL, 5000, &a)); /* 啟動了但沒做完：時間到也結束 */
    tc_close(&a);
    tc_close(&b);
}

static void test_surrender(void)
{
    TC a, b;
    CHECK(setup_game(&a, &b, "Erin", "Frank"));
    tc_send(&a, "LEAVE");
    CHECK(tc_expect(&b, "PLAYER_LEFT Erin leave", NULL));
    CHECK(tc_expect(&b, "GAME_OVER 1 1 surrender", NULL));
    CHECK(tc_quiet(&a, 300)); /* 離開的人不再收到房間的訊息 */
    tc_close(&a);
    tc_close(&b);
}

static void test_room_full(void)
{
    TC a, b, c;
    char lb[PROTO_MAX_LINE], lc[PROTO_MAX_LINE];
    CHECK(tc_hello(&a, "Host") && tc_hello(&b, "J1") && tc_hello(&c, "J2"));
    tc_send(&a, "CREATE_ROOM");
    CHECK(tc_expect(&a, "ROOM_JOINED ", lb));
    int room;
    sscanf(lb, "ROOM_JOINED %d", &room);

    tc_send(&b, "JOIN_ROOM %d", room);
    tc_send(&c, "JOIN_ROOM %d", room);
    CHECK(tc_recv(&b, lb, 2000) == 1 && tc_recv(&c, lc, 2000) == 1);
    int b_in = strncmp(lb, "ROOM_JOINED", 11) == 0;
    int c_in = strncmp(lc, "ROOM_JOINED", 11) == 0;
    CHECK(b_in + c_in == 1);
    CHECK(strncmp(b_in ? lc : lb, "ERR ROOM_FULL", 13) == 0);

    tc_send(&c, "JOIN_ROOM 9999");
    tc_send(&b, "JOIN_ROOM 9999");
    TC *loser = b_in ? &c : &b;
    TC *winner = b_in ? &b : &c;
    CHECK(tc_expect(winner, "PLAYER_JOINED Host", NULL));
    CHECK(tc_expect(winner, "ERR BAD_STATE", NULL)); /* 已經在房間裡 */
    CHECK(tc_expect(loser, "ERR NO_SUCH_ROOM", NULL));
    tc_close(&a);
    tc_close(&b);
    tc_close(&c);
}

static void test_bad_input(void)
{
    skip_pong = 0;
    TC t;
    CHECK(tc_open(&t));
    tc_send(&t, "PING");
    CHECK(tc_expect(&t, "PONG", NULL));
    tc_send(&t, "CREATE_ROOM");
    CHECK(tc_expect(&t, "ERR BAD_STATE", NULL)); /* 要先 HELLO */
    tc_send(&t, "garbage here");
    CHECK(tc_expect(&t, "ERR PARSE", NULL));
    tc_send(&t, "HELLO no-dash");
    CHECK(tc_expect(&t, "ERR PARSE", NULL));
    tc_send(&t, "HELLO Gina");
    CHECK(tc_expect(&t, "WELCOME ", NULL));
    tc_send(&t, "READY");
    CHECK(tc_expect(&t, "ERR BAD_STATE", NULL)); /* 不在房間裡 */

    char big[PROTO_MAX_LINE + 200];
    memset(big, 'x', sizeof(big));
    tc_raw(&t, big, sizeof(big));
    CHECK(tc_expect(&t, "ERR PARSE", NULL));
    char line[PROTO_MAX_LINE];
    CHECK(tc_recv(&t, line, 2000) == -1); /* 一行太長就斷線 */
    tc_close(&t);
    skip_pong = 1;
}

static void test_heartbeat(void)
{
    skip_pong = 0;
    TC idle, alive;
    CHECK(tc_hello(&idle, "Idle") && tc_hello(&alive, "Alive"));
    char line[PROTO_MAX_LINE];
    int closed = 0;
    for (int i = 0; i < 5; i++) { /* 5 秒內每秒 PING 一次 */
        tc_send(&alive, "PING");
        if (!tc_expect(&alive, "PONG", NULL))
            break;
        if (!closed && tc_recv(&idle, line, 1) == -1)
            closed = 1;
        sleep_ms(1000);
    }
    if (!closed)
        closed = tc_recv(&idle, line, 100) == -1;
    CHECK(closed); /* 不送 PING 的被斷線 */
    tc_send(&alive, "PING");
    CHECK(tc_expect(&alive, "PONG", NULL)); /* 有送 PING 的還活著 */
    tc_close(&idle);
    tc_close(&alive);
    skip_pong = 1;
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    if (map_load(&map, 1, "maps/map01.txt") != 0) {
        fprintf(stderr, "讀不到 maps/map01.txt，要在專案根目錄執行\n");
        return 1;
    }
    pid_t server = spawn_server(HEARTBEAT, TURN_LIMIT, GRACE, "build/test_server.log", &port);

    test_bad_input();
    test_lobby_and_turns();
    test_room_full();
    test_disconnect();
    test_reconnect();
    test_turn_timeout();
    test_vs_ai();
    test_pick_faction();
    test_surrender();
    test_full_games();
    test_heartbeat();

    CHECK(stop_server(server)); /* server 在整個過程都要活著 */

    if (failures) {
        fprintf(stderr, "%d / %d 個檢查失敗（server log 在 build/test_server.log）\n", failures, checks);
        return 1;
    }
    printf("全部通過（%d 個檢查）\n", checks);
    return 0;
}
