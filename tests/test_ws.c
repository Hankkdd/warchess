/* WebSocket 的測試：SHA-1／base64 的標準向量、RFC 6455 的握手範例，
 * 以及啟動真的 server，讓網頁版（WebSocket）和 TCP 版的 client 在同一間房開戰。
 * server 的 log 寫在 build/test_ws.log。
 */
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "protocol.h"
#include "spawn.h"
#include "ws.h"

static int failures = 0, checks = 0;

#define CHECK(cond)                                                                \
    do {                                                                           \
        checks++;                                                                  \
        if (!(cond)) {                                                             \
            fprintf(stderr, "%s:%d: CHECK 失敗：%s\n", __FILE__, __LINE__, #cond); \
            failures++;                                                            \
        }                                                                          \
    } while (0)

static void hex(const uint8_t *d, size_t n, char *out)
{
    for (size_t i = 0; i < n; i++)
        sprintf(out + i * 2, "%02x", d[i]);
}

static void test_crypto(void)
{
    uint8_t d[20];
    char h[41];
    sha1((const uint8_t *)"abc", 3, d);
    hex(d, 20, h);
    CHECK(strcmp(h, "a9993e364706816aba3e25717850c26c9cd0d89d") == 0);
    sha1((const uint8_t *)"", 0, d);
    hex(d, 20, h);
    CHECK(strcmp(h, "da39a3ee5e6b4b0d3255bfef95601890afd80709") == 0);
    const char *long_msg = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"; /* 56 bytes：要補到兩個區塊 */
    sha1((const uint8_t *)long_msg, strlen(long_msg), d);
    hex(d, 20, h);
    CHECK(strcmp(h, "84983e441c3bd26ebaae4aa1f95129e5e54670f1") == 0);

    char b[64];
    base64_encode((const uint8_t *)"Man", 3, b);
    CHECK(strcmp(b, "TWFu") == 0);
    base64_encode((const uint8_t *)"Ma", 2, b);
    CHECK(strcmp(b, "TWE=") == 0);
    base64_encode((const uint8_t *)"M", 1, b);
    CHECK(strcmp(b, "TQ==") == 0);

    /* RFC 6455 第 1.3 節的範例 */
    ws_accept_key("dGhlIHNhbXBsZSBub25jZQ==", b);
    CHECK(strcmp(b, "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=") == 0);

    HttpRequest hr;
    CHECK(http_parse("GET /ws HTTP/1.1\r\nHost: x\r\nupgrade: WebSocket\r\nSec-WebSocket-Key: abc==\r\n\r\n", &hr) == 0);
    CHECK(strcmp(hr.path, "/ws") == 0 && hr.upgrade && strcmp(hr.key, "abc==") == 0);
    CHECK(http_parse("POST / HTTP/1.1\r\n\r\n", &hr) == -1);
}

/* ---- 測試用的連線 ---- */

static int port;

static int open_conn(int p)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a = {0};
    a.sin_family = AF_INET;
    a.sin_port = htons((uint16_t)p);
    inet_pton(AF_INET, "127.0.0.1", &a.sin_addr);
    if (connect(fd, (struct sockaddr *)&a, sizeof(a)) != 0) {
        close(fd);
        return -1;
    }
    int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    return fd;
}

/* 收 n bytes（2 秒逾時）；回傳收到的長度 */
static size_t recv_n(int fd, void *buf, size_t n)
{
    size_t got = 0;
    while (got < n) {
        struct pollfd p = {.fd = fd, .events = POLLIN};
        if (poll(&p, 1, 2000) <= 0)
            break;
        ssize_t k = recv(fd, (char *)buf + got, n - got, 0);
        if (k <= 0)
            break;
        got += (size_t)k;
    }
    return got;
}

/* 收到空行為止（HTTP 回應的表頭） */
static int recv_http_head(int fd, char *out, size_t sz)
{
    size_t len = 0;
    while (len < sz - 1) {
        if (recv_n(fd, out + len, 1) != 1)
            return 0;
        len++;
        out[len] = '\0';
        if (len >= 4 && strcmp(out + len - 4, "\r\n\r\n") == 0)
            return 1;
    }
    return 0;
}

/* 送一個加了遮罩的文字 frame（瀏覽器送出的格式） */
static void ws_send(int fd, const char *text)
{
    size_t n = strlen(text);
    uint8_t f[600];
    size_t pos = 0;
    f[pos++] = 0x81;
    if (n < 126) {
        f[pos++] = 0x80 | (uint8_t)n;
    } else {
        f[pos++] = 0x80 | 126;
        f[pos++] = (uint8_t)(n >> 8);
        f[pos++] = (uint8_t)n;
    }
    const uint8_t mask[4] = {0x12, 0x34, 0x56, 0x78};
    memcpy(f + pos, mask, 4);
    pos += 4;
    for (size_t i = 0; i < n; i++)
        f[pos++] = (uint8_t)text[i] ^ mask[i % 4];
    send(fd, f, pos, MSG_NOSIGNAL);
}

/* 收一個 server 送來的 frame，回傳裡面的文字（去掉結尾換行）；失敗回傳 0 */
static int ws_recv(int fd, char *out, size_t sz)
{
    uint8_t h[2];
    if (recv_n(fd, h, 2) != 2)
        return 0;
    if ((h[0] & 0x0F) != 0x1 || (h[1] & 0x80))
        return 0; /* 要是文字 frame、server 送的不能有遮罩 */
    size_t n = h[1] & 0x7F;
    if (n == 126) {
        uint8_t e[2];
        if (recv_n(fd, e, 2) != 2)
            return 0;
        n = (size_t)e[0] << 8 | e[1];
    }
    if (n >= sz || recv_n(fd, out, n) != n)
        return 0;
    out[n] = '\0';
    if (n > 0 && out[n - 1] == '\n')
        out[n - 1] = '\0';
    return 1;
}

static int ws_expect(int fd, const char *prefix)
{
    char line[PROTO_MAX_LINE];
    int got;
    while ((got = ws_recv(fd, line, sizeof(line))) && (strncmp(line, "FACTION ", 8) == 0 || strncmp(line, "MODE ", 5) == 0))
        ; /* 進房時的陣營通知，這裡不檢查 */
    if (!got) {
        fprintf(stderr, "  網頁端期待「%s」，沒收到 frame\n", prefix);
        return 0;
    }
    if (strncmp(line, prefix, strlen(prefix)) != 0) {
        fprintf(stderr, "  網頁端期待「%s」，收到「%s」\n", prefix, line);
        return 0;
    }
    return 1;
}

/* TCP 端：收一行 */
static int tcp_expect(int fd, LineBuf *lb, const char *prefix)
{
    char line[PROTO_MAX_LINE];
    for (;;) {
        int r = linebuf_pop(lb, line, sizeof(line));
        if (r == 1 && (strncmp(line, "FACTION ", 8) == 0 || strncmp(line, "MODE ", 5) == 0))
            continue; /* 進房時的陣營通知，這裡不檢查 */
        if (r == 1)
            break;
        char chunk[512];
        struct pollfd p = {.fd = fd, .events = POLLIN};
        ssize_t k;
        if (poll(&p, 1, 2000) <= 0 || (k = recv(fd, chunk, sizeof(chunk), 0)) <= 0) {
            fprintf(stderr, "  TCP 端期待「%s」，沒收到\n", prefix);
            return 0;
        }
        linebuf_push(lb, chunk, (size_t)k);
    }
    if (strncmp(line, prefix, strlen(prefix)) != 0) {
        fprintf(stderr, "  TCP 端期待「%s」，收到「%s」\n", prefix, line);
        return 0;
    }
    return 1;
}

static int ws_connect(void)
{
    int fd = open_conn(port + 1);
    if (fd < 0)
        return -1;
    const char *req = "GET /ws HTTP/1.1\r\nHost: localhost\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                      "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\nSec-WebSocket-Version: 13\r\n\r\n";
    send(fd, req, strlen(req), MSG_NOSIGNAL);
    char head[1024];
    if (!recv_http_head(fd, head, sizeof(head)) || strncmp(head, "HTTP/1.1 101", 12) != 0 ||
        !strstr(head, "Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=")) {
        close(fd);
        return -1;
    }
    return fd;
}

static void test_http(void)
{
    char head[1024];
    /* 只提供固定的幾個檔案，其他一律 404 */
    int fd = open_conn(port + 1);
    const char *bad = "GET /../maps/map01.txt HTTP/1.1\r\nHost: x\r\n\r\n";
    send(fd, bad, strlen(bad), MSG_NOSIGNAL);
    CHECK(recv_http_head(fd, head, sizeof(head)) && strncmp(head, "HTTP/1.1 404", 12) == 0);
    close(fd);

    /* /ws 以外的路徑不能升級 */
    fd = open_conn(port + 1);
    const char *up = "GET /other HTTP/1.1\r\nUpgrade: websocket\r\nSec-WebSocket-Key: abc==\r\n\r\n";
    send(fd, up, strlen(up), MSG_NOSIGNAL);
    char c;
    CHECK(recv_n(fd, &c, 1) == 0); /* 直接關掉 */
    close(fd);
}

static void test_cross_play(void)
{
    int w = ws_connect();
    CHECK(w >= 0);
    if (w < 0)
        return;
    ws_send(w, "HELLO Web\n");
    CHECK(ws_expect(w, "WELCOME "));
    /* 一則指令分在兩個 frame、一個 frame 裡有兩則指令 */
    ws_send(w, "CREATE_");
    ws_send(w, "ROOM\nPING\n");
    CHECK(ws_expect(w, "ROOM_JOINED "));
    CHECK(ws_expect(w, "PONG"));

    int t = open_conn(port);
    LineBuf lb;
    linebuf_init(&lb);
    const char *hello = "HELLO Tcp\nJOIN_ROOM 1\nREADY\n";
    send(t, hello, strlen(hello), MSG_NOSIGNAL);
    CHECK(tcp_expect(t, &lb, "WELCOME "));
    CHECK(tcp_expect(t, &lb, "ROOM_JOINED 1 1"));
    CHECK(tcp_expect(t, &lb, "PLAYER_JOINED Web"));
    CHECK(ws_expect(w, "PLAYER_JOINED Tcp"));

    ws_send(w, "READY\n");
    CHECK(ws_expect(w, "SNAPSHOT "));
    CHECK(ws_expect(w, "TIMER "));
    CHECK(tcp_expect(t, &lb, "SNAPSHOT "));
    CHECK(tcp_expect(t, &lb, "TIMER "));

    /* 網頁端行動，兩邊都收到同一則事件 */
    ws_send(w, "ACTIVATE 0\n");
    CHECK(ws_expect(w, "EV_ACTIVATE 1 0"));
    CHECK(tcp_expect(t, &lb, "EV_ACTIVATE 1 0"));

    /* 網頁端送 close frame：server 斷線處理，TCP 端收到對手斷線 */
    uint8_t close_frame[6] = {0x88, 0x80, 0, 0, 0, 0};
    send(w, close_frame, sizeof(close_frame), MSG_NOSIGNAL);
    CHECK(tcp_expect(t, &lb, "PLAYER_DISCONNECTED Web"));
    close(w);
    close(t);
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    test_crypto();

    pid_t server = spawn_server(10, 45, 5, "build/test_ws.log", &port);
    test_http();
    test_cross_play();
    CHECK(stop_server(server));

    if (failures) {
        fprintf(stderr, "%d / %d 個檢查失敗（server log 在 build/test_ws.log）\n", failures, checks);
        return 1;
    }
    printf("  網頁版：WebSocket 握手、frame 拆解、網頁與 TCP client 同房對戰都正常\n");
    printf("全部通過（%d 個檢查）\n", checks);
    return 0;
}
