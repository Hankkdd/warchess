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
    int id;
    char name[PROTO_MAX_NAME];
    int has_hello;
    Room *room;
    int seat;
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

struct Room {
    int id;
    pthread_mutex_t mu;
    RoomState state;
    Client *seats[NUM_SEATS];
    int ready[NUM_SEATS];
    Match match;
    unsigned dice_seed;
    Room *next;
};

typedef struct {
    pthread_mutex_t mu;
    Room *rooms;
    Client *clients;
    int next_room_id;
    int next_player_id;
    int heartbeat_timeout; /* 秒；0 表示不檢查（方便用 nc 手動測） */
    Map map;
} Lobby;

void lobby_init(Lobby *L, const Map *map, int heartbeat_timeout);

/* 新連線：登記到大廳並啟動它的 writer thread */
Client *client_new(Lobby *L, int fd);
/* 處理收到的一行（已去掉換行） */
void client_handle_line(Lobby *L, Client *c, const char *line);
/* 送一則 ERR（例如一行太長），之後呼叫的人會斷線 */
void client_send_err(Client *c, ErrCode e, const char *message);
/* 連線結束：離開房間（對局中判負）、從大廳移除、等 writer 送完、關 socket、釋放 */
void client_disconnect(Lobby *L, Client *c);

/* 計時 thread 每秒呼叫：太久沒收到訊息的連線直接 shutdown，由它的 reader 收尾 */
void lobby_check_heartbeats(Lobby *L);

#endif
