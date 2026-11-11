/* lobby.h — 大廳、房間、連線，以及每則指令的處理
 *
 * 鎖的規則（見 docs/design.md「執行緒與並行」）：
 *   - 大廳鎖 L->mu 保護房間列表與連線列表；房間鎖 r->mu 保護該房的戰局
 *   - 需要兩把時一律先大廳、後房間
 *   - 拿著鎖時不寫 socket，只放進 Outbox
 *   - 同一間房的事件在房間鎖內配發 seq 並放進兩人的佇列，所以兩人收到的順序相同
 *
 * Client 的 room / seat / has_hello 只有它自己的 reader thread 會改，
 * 所以自己的 thread 讀它們不用鎖；別的 thread 只透過房間（拿著房間鎖）碰到別人。
 */
#ifndef LOBBY_H
#define LOBBY_H

#include <pthread.h>
#include <stdatomic.h>

#include "game.h"
#include "match.h"
#include "outbox.h"
#include "protocol.h"

typedef struct Room Room;

typedef struct Client {
    int fd;
    int ws; /* 從 WebSocket port 連進來的（網頁版）：收的時候要解 frame、送的時候要包 frame；建立後不再改 */
    int id;
    char name[PROTO_MAX_NAME];
    int has_hello;
    char token[PROTO_TOKEN_LEN]; /* 重連時要帶回來，證明是本人 */
    Room *room;
    int seat;
    atomic_int ws_open;    /* 網頁版：WebSocket 握手完成了（在那之前這條連線可能還在傳網頁檔案） */
    long last_ping;        /* 網頁版：上次送 WebSocket ping 的時間（秒），只有計時 thread 碰 */
    atomic_long last_seen; /* 最後一次收到訊息的時間（秒），計時 thread 會讀 */
    Outbox out;
    pthread_t writer;
    struct Client *next; /* 大廳的連線列表 */
} Client;

typedef enum {
    ROOM_WAITING = 0,
    ROOM_PLAYING,
    ROOM_OVER,
} RoomState;

/* 對局中斷線的玩家：席位先保留，期限內帶 id 和 token 回來就能接回去 */
typedef struct {
    int active;
    int player_id;
    char token[PROTO_TOKEN_LEN];
    char name[PROTO_MAX_NAME];
    long long deadline_ms;
} Reservation;

struct Room {
    int id;
    pthread_mutex_t mu;
    RoomState state;
    Client *seats[NUM_SEATS];
    Reservation reserve[NUM_SEATS];
    int ready[NUM_SEATS];
    Faction faction[NUM_SEATS]; /* 房間等待時選的陣營，預設王國遊騎隊 */
    GameMode mode;              /* 勝利條件，房間裡任一方都可以改；預設斬首 */
    Match match;
    unsigned dice_seed;
    long long turn_deadline_ms; /* 這次啟動的期限；0 表示不計時 */
    int ai_seat;                /* 對電腦的房：bot 坐哪一席；-1 表示沒有 */
    long long ai_next_ms;       /* bot 下一步的時間（每步之間停一下，玩家才看得清楚） */
    unsigned ai_seed;
    Room *next;
};

typedef struct {
    pthread_mutex_t mu;
    Room *rooms;
    Client *clients;
    int next_room_id;
    int next_player_id;
    int heartbeat_timeout; /* 秒；0 表示不檢查（方便用 nc 手動測） */
    int turn_limit;        /* 每次啟動的秒數；0 表示不計時 */
    int grace;             /* 對局中斷線保留席位的秒數；0 表示直接判負 */
    int ai_delay_ms;       /* 對電腦時 bot 每步的間隔；0 表示馬上下（測試用） */
    Map map;
} Lobby;

void lobby_init(Lobby *L, const Map *map, int heartbeat_timeout, int turn_limit, int grace, int ai_delay_ms);

/* 新連線：登記到大廳並啟動它的 writer thread；ws 表示是 WebSocket 連線 */
Client *client_new(Lobby *L, int fd, int ws);
/* 處理收到的一行（已去掉換行） */
void client_handle_line(Lobby *L, Client *c, const char *line);
/* 送一則 ERR（例如一行太長），之後呼叫的人會斷線 */
void client_send_err(Client *c, ErrCode e, const char *message);
/* 連線結束：離開房間（對局中保留席位等重連）、從大廳移除、等 writer 送完、關 socket、釋放 */
void client_disconnect(Lobby *L, Client *c);

/* 計時 thread 定時呼叫：
 *   - 太久沒收到訊息的連線直接 shutdown，由它的 reader 收尾
 *   - 回合逾時：自動結束目前這次啟動
 *   - 保留的席位過期：判負 */
void lobby_tick(Lobby *L);

#endif
