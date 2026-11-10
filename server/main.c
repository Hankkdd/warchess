/* server 進入點：accept 迴圈、每個連線一個 reader thread、一個計時 thread
 *
 * 用法：./bin/server [-t 心跳逾時秒數] [-T 回合限時秒數] [-g 斷線保留秒數] [-w 網頁 port] [-b 位址] [-m 地圖檔] [port]
 *   -t 0 關掉心跳檢查，方便用 nc 手動測（nc 不會自己送 PING）
 *   -T 0 不限時；-g 0 斷線直接判負
 *   -a 對電腦時 bot 每步的間隔（毫秒，預設 1000；攻擊之後再多停 1 秒）
 *   -b 只聽這個位址（預設全部介面），例如部署時只開在 Tailscale 上
 *   -w 網頁版用的 port（預設 9528，0 表示不開）：瀏覽器打開 http://主機:9528/ 拿網頁，
 *      網頁再用 ws://主機:9528/ws 連回來；兩個 port 用 select() 一起等
 */
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "game.h"
#include "lobby.h"
#include "protocol.h"
#include "ws.h"

#define DEFAULT_PORT 9527
#define DEFAULT_HEARTBEAT 10
#define DEFAULT_GRACE 30
#define DEFAULT_WEB_PORT 9528
#define WEB_DIR "web" /* make web 的輸出 */

static Lobby lobby;


/* ---- 網頁版：HTTP 與 WebSocket 握手 ---- */

static void send_all(int fd, const void *buf, size_t len)
{
    const char *p = buf;
    while (len > 0) {
        ssize_t k = send(fd, p, len, MSG_NOSIGNAL);
        if (k <= 0)
            return;
        p += k;
        len -= (size_t)k;
    }
}

/* 只提供 make web 產生的那幾個檔案，其他路徑一律 404，不會讀到 web/ 以外的東西 */
static void serve_file(int fd, const char *path)
{
    static const struct {
        const char *url, *file, *type;
    } files[] = {
        {"/", "index.html", "text/html; charset=utf-8"},
        {"/index.html", "index.html", "text/html; charset=utf-8"},
        {"/warchess.js", "warchess.js", "text/javascript"},
        {"/warchess.wasm", "warchess.wasm", "application/wasm"},
        {"/warchess.data", "warchess.data", "application/octet-stream"},
    };
    char clean[128];
    snprintf(clean, sizeof(clean), "%s", path);
    char *q = strchr(clean, '?'); /* 網址後面的 ?name=… 是給網頁自己看的 */
    if (q)
        *q = '\0';

    for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
        if (strcmp(clean, files[i].url) != 0)
            continue;
        char fp[256];
        snprintf(fp, sizeof(fp), "%s/%s", WEB_DIR, files[i].file);
        FILE *f = fopen(fp, "rb");
        struct stat st;
        if (!f || fstat(fileno(f), &st) != 0) {
            if (f)
                fclose(f);
            break;
        }
        char hdr[256];
        int n = snprintf(hdr, sizeof(hdr),
                         "HTTP/1.1 200 OK\r\nContent-Type: %s\r\nContent-Length: %lld\r\n"
                         "Cache-Control: no-cache\r\nConnection: close\r\n\r\n",
                         files[i].type, (long long)st.st_size);
        send_all(fd, hdr, (size_t)n);
        char buf[16384];
        size_t k;
        while ((k = fread(buf, 1, sizeof(buf), f)) > 0)
            send_all(fd, buf, k);
        fclose(f);
        return;
    }
    const char *nf = "HTTP/1.1 404 Not Found\r\nContent-Length: 9\r\nConnection: close\r\n\r\nnot found";
    send_all(fd, nf, strlen(nf));
}

/* 讀 HTTP 請求：是 /ws 的 WebSocket 升級就完成握手回傳 1；一般的 GET 就送檔案回傳 0（之後關掉連線） */
static int web_handshake(Client *c)
{
    char req[4096];
    size_t len = 0;
    while (len < sizeof(req) - 1) {
        ssize_t n = recv(c->fd, req + len, sizeof(req) - 1 - len, 0);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return 0;
        len += (size_t)n;
        req[len] = '\0';
        if (strstr(req, "\r\n\r\n"))
            break;
    }
    HttpRequest hr;
    if (!strstr(req, "\r\n\r\n") || http_parse(req, &hr) != 0)
        return 0;
    if (!hr.upgrade) {
        serve_file(c->fd, hr.path);
        return 0;
    }
    if (strcmp(hr.path, "/ws") != 0 || !hr.key[0])
        return 0;

    char accept[32], resp[256];
    ws_accept_key(hr.key, accept);
    int n = snprintf(resp, sizeof(resp),
                     "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                     "Sec-WebSocket-Accept: %s\r\n\r\n",
                     accept);
    /* 這時還沒有任何訊息排進佇列（要等 client 送 HELLO），所以直接送不會跟 writer 搶 */
    send_all(c->fd, resp, (size_t)n);
    atomic_store(&c->last_seen, (long)time(NULL));
    atomic_store(&c->ws_open, 1); /* 從這裡開始計時 thread 才會送 ping，不會插進 HTTP 回應裡 */
    return 1;
}

typedef struct {
    LineBuf *lb;
    int overflow;
} Feed;

static void feed_bytes(void *ctx, const char *p, size_t len)
{
    Feed *f = ctx;
    if (linebuf_push(f->lb, p, len) != 0)
        f->overflow = 1;
}

static void *reader_main(void *arg)
{
    Client *c = arg;
    LineBuf lb;
    linebuf_init(&lb);
    WsDecoder dec;
    ws_decoder_init(&dec);
    char chunk[PROTO_MAX_LINE];
    char line[PROTO_MAX_LINE];

    if (c->ws && !web_handshake(c))
        goto done;

    for (;;) {
        ssize_t n = recv(c->fd, chunk, sizeof(chunk), 0);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            break; /* 對方關閉、出錯，或被計時 thread shutdown */
        int overflow;
        if (c->ws) {
            /* 拆掉 WebSocket frame，裡面的文字跟 TCP 版一樣交給拆行 */
            atomic_store(&c->last_seen, (long)time(NULL)); /* pong 也算：瀏覽器分頁在背景時只剩 pong 會進來 */
            Feed f = {&lb, 0};
            if (ws_decode(&dec, (const uint8_t *)chunk, (size_t)n, feed_bytes, &f) != WS_OK)
                break;
            overflow = f.overflow;
        } else {
            overflow = linebuf_push(&lb, chunk, (size_t)n) != 0;
        }
        if (overflow) {
            client_send_err(c, E_PARSE, "line_too_long");
            goto done;
        }
        int r;
        while ((r = linebuf_pop(&lb, line, sizeof(line))) == 1)
            client_handle_line(&lobby, c, line);
        if (r < 0) {
            client_send_err(c, E_PARSE, "line_too_long");
            goto done;
        }
    }
done:
    client_disconnect(&lobby, c);
    return NULL;
}

static void *timer_main(void *arg)
{
    (void)arg;
    for (;;) {
        struct timespec ts = {0, 200 * 1000000L}; /* 0.2 秒檢查一次，逾時最多晚 0.2 秒 */
        nanosleep(&ts, NULL);
        lobby_tick(&lobby);
    }
    return NULL;
}

static const char *bind_addr = NULL;

static int listen_on(int port)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        perror("socket");
        return -1;
    }
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));

    struct sockaddr_in addr = {0};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind_addr && inet_pton(AF_INET, bind_addr, &addr.sin_addr) != 1) {
        fprintf(stderr, "看不懂的位址：%s\n", bind_addr);
        close(fd);
        return -1;
    }
    addr.sin_port = htons((uint16_t)port);
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("bind");
        close(fd);
        return -1;
    }
    if (listen(fd, 16) < 0) {
        perror("listen");
        close(fd);
        return -1;
    }
    return fd;
}

int main(int argc, char *argv[])
{
    int heartbeat = DEFAULT_HEARTBEAT;
    int turn_limit = TURN_SECONDS;
    int grace = DEFAULT_GRACE;
    int web_port = DEFAULT_WEB_PORT;
    int ai_delay = 1000;
    const char *map_path = "maps/map01.txt";
    int opt;
    while ((opt = getopt(argc, argv, "t:T:g:w:b:a:m:")) != -1) {
        switch (opt) {
        case 't': heartbeat = atoi(optarg); break;
        case 'T': turn_limit = atoi(optarg); break;
        case 'g': grace = atoi(optarg); break;
        case 'w': web_port = atoi(optarg); break;
        case 'b': bind_addr = optarg; break;
        case 'a': ai_delay = atoi(optarg); break;
        case 'm': map_path = optarg; break;
        default:
            fprintf(stderr, "用法：%s [-t 心跳逾時秒數] [-T 回合限時秒數] [-g 斷線保留秒數] [-w 網頁 port] [-b 位址] [-m 地圖檔] [port]\n",
                    argv[0]);
            return 2;
        }
    }
    int port = optind < argc ? atoi(argv[optind]) : DEFAULT_PORT;

    Map map;
    if (map_load(&map, 1, map_path) != 0) {
        fprintf(stderr, "無法載入 %s（要在專案根目錄執行）\n", map_path);
        return 1;
    }

    signal(SIGPIPE, SIG_IGN);
    lobby_init(&lobby, &map, heartbeat, turn_limit, grace, ai_delay);

    int lfd = listen_on(port);
    if (lfd < 0)
        return 1;
    int wfd = web_port > 0 ? listen_on(web_port) : -1;
    if (web_port > 0 && wfd < 0)
        return 1;

    pthread_t timer;
    pthread_create(&timer, NULL, timer_main, NULL);
    pthread_detach(timer);

    fprintf(stderr, "[server] 在 port %d 等待連線，網頁版 port %d（心跳逾時 %d 秒、回合限時 %d 秒、斷線保留 %d 秒；0 表示關閉）\n",
            port, web_port, heartbeat, turn_limit, grace);

    for (;;) {
        /* 同時等 TCP 和網頁兩個 port */
        fd_set rs;
        FD_ZERO(&rs);
        FD_SET(lfd, &rs);
        int maxfd = lfd;
        if (wfd >= 0) {
            FD_SET(wfd, &rs);
            if (wfd > maxfd)
                maxfd = wfd;
        }
        if (select(maxfd + 1, &rs, NULL, NULL, NULL) < 0) {
            if (errno == EINTR)
                continue;
            perror("select");
            continue;
        }
        int listeners[2] = {lfd, wfd};
        for (int li = 0; li < 2; li++) {
            int l = listeners[li];
            if (l < 0 || !FD_ISSET(l, &rs))
                continue;
            struct sockaddr_in peer;
            socklen_t len = sizeof(peer);
            int fd = accept(l, (struct sockaddr *)&peer, &len);
            if (fd < 0) {
                if (errno != EINTR)
                    perror("accept");
                continue;
            }
            /* 訊息都很小又要即時，關掉 Nagle，不然每則訊息可能多等幾十 ms */
            int one = 1;
            setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
            Client *c = client_new(&lobby, fd, l == wfd);
            if (!c) {
                close(fd);
                continue;
            }
            int id = c->id; /* reader 啟動後 c 隨時可能因為斷線被釋放，之後不能再碰 */
            pthread_t t;
            if (pthread_create(&t, NULL, reader_main, c) != 0) {
                client_disconnect(&lobby, c);
                continue;
            }
            pthread_detach(t);
            char ip[INET_ADDRSTRLEN];
            inet_ntop(AF_INET, &peer.sin_addr, ip, sizeof(ip));
            fprintf(stderr, "[server] 新連線 %s:%d → 玩家 %d%s\n", ip, ntohs(peer.sin_port), id,
                    l == wfd ? "（網頁）" : "");
        }
    }
}
