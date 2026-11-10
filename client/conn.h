/* conn.h — client 的連線：一個網路 thread 收訊息、拆行、放進佇列
 *
 * 只有主迴圈會改本地狀態：網路 thread 只把收到的完整一行放進佇列，
 * 主迴圈每一幀用 conn_poll 取出來交給 session 處理，所以畫面那邊不用加鎖。
 * 送出則直接在主迴圈呼叫 conn_send（只有主迴圈會送）。
 */
#ifndef CONN_H
#define CONN_H

#include "protocol.h"

typedef struct LineNode {
    struct LineNode *next;
    char line[PROTO_MAX_LINE];
} LineNode;

#ifdef __EMSCRIPTEN__
/* 網頁版（conn_web.c）：用瀏覽器的 WebSocket，收訊息是事件回呼，不需要 thread */
typedef struct {
    int ws;      /* EMSCRIPTEN_WEBSOCKET_T */
    int open;
    LineBuf lb;
    char *pending; /* 連線建立前要送的訊息先存起來 */
    size_t pending_len;
    LineNode *head, *tail;
    int closed;
} Conn;
#else
#include <pthread.h>
typedef struct {
    int fd;
    pthread_t thread;
    pthread_mutex_t mu;
    LineNode *head, *tail;
    int closed; /* server 關閉連線或出錯 */
} Conn;
#endif

/* 連線並啟動網路 thread；失敗回傳 -1 */
int conn_open(Conn *c, const char *host, int port);
/* 送一行（line 要以 '\n' 結尾）；失敗回傳 -1 */
int conn_send(Conn *c, const char *line, int len);
/* 取一行：1 取到、0 佇列是空的、-1 連線已關閉且佇列清空 */
int conn_poll(Conn *c, char *out);
/* 讓連線馬上斷掉（之後 conn_poll 會回傳 -1），用在送不出去的時候 */
void conn_abort(Conn *c);
void conn_close(Conn *c);

#endif
