/* protocol.h — 文字協定的解析與組裝
 *
 * 一行一則、以 '\n' 結尾、最長 PROTO_MAX_LINE bytes（含 '\n'），
 * 格式為「類型 參數1 參數2 …」，空白分隔。完整說明見 docs/design.md。
 *
 * fmt_* 產生的字串都以 '\n' 結尾，可以直接 send()；
 * parse_* 吃的是已經去掉 '\n' 的一行（linebuf_pop 的輸出）。
 */
#ifndef PROTOCOL_H
#define PROTOCOL_H

#include <stddef.h>

#include "game.h"

#define PROTO_MAX_LINE 1024 /* 8 + 8 名隊員的快照要放得下 */
#define PROTO_MAX_ARGS 48 /* SNAPSHOT 有 18 + 最多 NUM_UNITS 個欄位 */
#define PROTO_MAX_NAME 16 /* 暱稱：英數字，1–15 字 */

/* ---- 拆行 ---- */

/* TCP 是位元組串流：recv() 可能只收到半行或一次多行，先放進這個緩衝區再一行一行取 */
typedef struct {
    char buf[PROTO_MAX_LINE * 2];
    size_t len;
} LineBuf;

void linebuf_init(LineBuf *lb);
/* 放入新收到的資料；超過容量回傳 -1 */
int linebuf_push(LineBuf *lb, const char *data, size_t n);
/* 取出一行（不含 '\n'、'\r'）放到 out；沒有完整的一行回傳 0，取到回傳 1，該行太長回傳 -1 */
int linebuf_pop(LineBuf *lb, char *out, size_t outsz);

/* 把一行切成 argv（會改寫 line）；回傳參數個數 */
int proto_split(char *line, char *argv[], int max);

/* ---- Client → Server ---- */

#define PROTO_TOKEN_LEN 16 /* 重連用的 token：8 個十六進位字元 */

#define PROTO_MAX_ROOMS 8 /* ROOMS 最多列幾間 */

typedef enum {
    CMD_HELLO = 0,
    CMD_RECONNECT,
    CMD_CREATE_ROOM,
    CMD_CREATE_AI_ROOM, /* 開一間對電腦的房：席位 1 由 server 上的 bot 負責 */
    CMD_JOIN_ROOM,
    CMD_READY,
    CMD_ACTIVATE,
    CMD_MOVE,
    CMD_SHOOT,
    CMD_MELEE,
    CMD_CHARGE,
    CMD_AIM,
    CMD_HEAL,
    CMD_MARK,
    CMD_SKILL,        /* 其他陣營的主動技能：unit target（沒有對象給 -1） */
    CMD_END_ACTIVATION,
    CMD_PASS,         /* 放棄這次反擊 */
    CMD_PICK_FACTION, /* 房間等待時選陣營 */
    CMD_SYNC,
    CMD_LEAVE,
    CMD_PING,
    CMD_LIST_ROOMS, /* 要等待中的房間列表（大廳用，點一下就能加入，不用打房號） */
    CMD_PICK_MODE,  /* 房間等待時選勝利條件 */
} CmdType;

typedef struct {
    CmdType type;
    char name[PROTO_MAX_NAME]; /* HELLO */
    int player_id;             /* RECONNECT */
    char token[PROTO_TOKEN_LEN]; /* RECONNECT */
    int room_id;               /* JOIN_ROOM */
    int unit;                  /* 對局指令都有：做動作的隊員 */
    int x, y;                  /* MOVE / CHARGE 的目的地 */
    int target;                /* SHOOT / MELEE / CHARGE / HEAL / MARK / SKILL */
    int faction;               /* PICK_FACTION */
    int mode;                  /* PICK_MODE */
} Cmd;

/* 格式錯誤（類型未知、參數數量不對、不是數字、暱稱不合法）回傳 E_PARSE */
ErrCode parse_cmd(const char *line, Cmd *out);
/* 回傳寫入的長度，空間不夠回傳 -1 */
int fmt_cmd(char *buf, size_t sz, const Cmd *c);

/* ---- Server → Client ---- */

typedef enum {
    SM_WELCOME = 0,   /* player_id token */
    SM_ROOM_JOINED,   /* room_id seat */
    SM_PLAYER_JOINED, /* name */
    SM_PLAYER_LEFT,   /* name reason */
    SM_PLAYER_DISCONNECTED, /* name seconds：對手斷線，席位保留幾秒 */
    SM_PLAYER_BACK,   /* name：對手重連回來 */
    SM_TIMER,         /* limit seconds：每次啟動的限時、這一次還剩幾秒 */
    SM_FACTION,       /* seat faction：房間裡某一席選了哪個陣營 */
    SM_SNAPSHOT,      /* snap（不含地圖格子，只有 snap.map.id） */
    SM_EVENT,         /* ev：EV_* 與 GAME_OVER */
    SM_ERR,           /* err message */
    SM_PONG,
    SM_ROOMS,         /* n 然後 n 組 room_id host：等人加入的房間 */
    SM_MODE,          /* mode：房間的勝利條件 */
} SrvMsgType;

typedef struct {
    SrvMsgType type;
    int player_id;
    int room_id;
    int seat;
    char name[PROTO_MAX_NAME];
    char reason[16];  /* PLAYER_LEFT：leave / disconnect */
    char token[PROTO_TOKEN_LEN]; /* WELCOME */
    int seconds;      /* PLAYER_DISCONNECTED：保留秒數；TIMER：剩餘秒數 */
    int limit;        /* TIMER：限時 */
    int faction;      /* FACTION */
    int mode;         /* MODE */
    GameState snap;
    Event ev;
    ErrCode err;
    char message[64]; /* ERR 的說明，單一 token */
    int room_n;       /* ROOMS */
    int room_ids[PROTO_MAX_ROOMS];
    char room_host[PROTO_MAX_ROOMS][PROTO_MAX_NAME];
} SrvMsg;

ErrCode parse_srv(const char *line, SrvMsg *out);
int fmt_srv(char *buf, size_t sz, const SrvMsg *m);

/* 常用的捷徑 */
int fmt_event(char *buf, size_t sz, const Event *ev);
int fmt_snapshot(char *buf, size_t sz, const GameState *g);
int fmt_err(char *buf, size_t sz, ErrCode e, const char *message);

int valid_name(const char *name);
int valid_token(const char *token);

#endif
