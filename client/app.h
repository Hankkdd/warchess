/* app.h — 把連線、session、自動操作（給測試與展示用）接在一起；畫面層共用 */
#ifndef APP_H
#define APP_H

#include "conn.h"
#include "session.h"

#define RECONNECT_WINDOW_MS 30000 /* 跟 server 預設保留席位的時間一樣 */

typedef struct {
    Conn conn;
    Session s;
    int connected;

    /* 自動操作：方便一個人測試或展示 */
    int auto_create;  /* 進大廳就開房 */
    int auto_ai;      /* 進大廳就開一間對電腦的房 */
    int auto_join;    /* 進大廳就加入這間房（> 0 才有效） */
    int auto_ready;   /* 對手進房就按準備 */
    int auto_faction; /* 進房就選這個陣營；-1 表示不自動選 */
    int picked;       /* 已經自動選過陣營 */
    int bot;          /* 輪到自己時由 bot 自動下 */
    int bot_delay_ms; /* bot 每步之間至少隔多久，方便看清楚 */
    int quit_on_over; /* 對局結束就結束程式 */
    unsigned bot_seed;
    long long last_bot_ms;
    int did_auto_room;
    int quit;

    /* 斷線重連 */
    char host[128];
    int port;
    long long reconnect_until; /* 超過就放棄 */
    long long next_try;
} App;

long long now_ms(void);

/* 連線並送 HELLO；失敗回傳 -1 */
int app_connect(App *a, const Map *map, const char *name, const char *host, int port);
/* 每一幀呼叫：取出所有收到的訊息交給 session、送心跳、跑自動操作 */
void app_pump(App *a);
void app_close(App *a);

#endif
