/* server 進入點：accept 迴圈、每個連線一個 reader thread、一個計時 thread
 *
 * 用法：./bin/server [-t 心跳逾時秒數] [-T 回合限時秒數] [-g 斷線保留秒數] [-m 地圖檔] [port]
 *   -t 0 關掉心跳檢查，方便用 nc 手動測（nc 不會自己送 PING）
 *   -T 0 不限時；-g 0 斷線直接判負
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
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "game.h"
#include "lobby.h"
#include "protocol.h"

#define DEFAULT_PORT 9527
#define DEFAULT_HEARTBEAT 10
#define DEFAULT_GRACE 30

static Lobby lobby;


static void *reader_main(void *arg)
{
    Client *c = arg;
    LineBuf lb;
    linebuf_init(&lb);
    char chunk[PROTO_MAX_LINE];
    char line[PROTO_MAX_LINE];

    for (;;) {
        ssize_t n = recv(c->fd, chunk, sizeof(chunk), 0);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            break; /* 對方關閉、出錯，或被計時 thread shutdown */
        if (linebuf_push(&lb, chunk, (size_t)n) != 0) {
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
    const char *map_path = "maps/map01.txt";
    int opt;
    while ((opt = getopt(argc, argv, "t:T:g:m:")) != -1) {
        switch (opt) {
        case 't': heartbeat = atoi(optarg); break;
        case 'T': turn_limit = atoi(optarg); break;
        case 'g': grace = atoi(optarg); break;
        case 'm': map_path = optarg; break;
        default:
            fprintf(stderr, "用法：%s [-t 心跳逾時秒數] [-T 回合限時秒數] [-g 斷線保留秒數] [-m 地圖檔] [port]\n",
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
    lobby_init(&lobby, &map, heartbeat, turn_limit, grace);

    int lfd = listen_on(port);
    if (lfd < 0)
        return 1;

    pthread_t timer;
    pthread_create(&timer, NULL, timer_main, NULL);
    pthread_detach(timer);

    fprintf(stderr, "[server] 在 port %d 等待連線（心跳逾時 %d 秒、回合限時 %d 秒、斷線保留 %d 秒；0 表示關閉）\n",
            port, heartbeat, turn_limit, grace);

    for (;;) {
        struct sockaddr_in peer;
        socklen_t len = sizeof(peer);
        int fd = accept(lfd, (struct sockaddr *)&peer, &len);
        if (fd < 0) {
            if (errno == EINTR)
                continue;
            perror("accept");
            continue;
        }
        /* 訊息都很小又要即時，關掉 Nagle，不然每則訊息可能多等幾十 ms */
        int one = 1;
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
        Client *c = client_new(&lobby, fd);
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
        fprintf(stderr, "[server] 新連線 %s:%d → 玩家 %d\n", ip, ntohs(peer.sin_port), id);
    }
}
