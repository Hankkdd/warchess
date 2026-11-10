/* game.h — 共用規則模組（client 與 server 都編譯進去）
 *
 * 規則只寫一份：
 *   - validate_*：這個動作合不合法（client 送出前擋、server 收到後再驗）
 *   - apply_event：事件套用後的狀態（兩邊用同一份程式碼，結果才會一致）
 *   - game_* 查詢：輪到誰、回合是否結束、是否全滅等，都只看狀態、沒有隨機性
 * 擲骰不在這裡，只在 server（server/match.c）。
 *
 * PoC 規則（之後可調）：
 *   - 距離只算上下左右（曼哈頓距離）
 *   - 每次啟動有 AP_PER_ACTIVATION 點行動點；移動 1 格或射擊 1 次各花 1 點
 *   - 射擊不看視線，只看距離；擲 d20 ≥ need 命中
 *   - 行動點用完就自動結束啟動；之後換對方，對方沒有可啟動的隊員就由同一方繼續
 *   - 雙方都沒有可啟動的隊員時，回合結束（由 server 送 EV_ROUND）
 *   - 每回合由席位 0 先手
 */
#ifndef GAME_H
#define GAME_H

#include <stdint.h>

#define MAP_W 8
#define MAP_H 6
#define NUM_SEATS 2
#define UNITS_PER_SEAT 4
#define NUM_UNITS (NUM_SEATS * UNITS_PER_SEAT) /* 席位 0 → 0–3，席位 1 → 4–7 */
#define MAX_ROUNDS 5
#define AP_PER_ACTIVATION 2
#define DICE_SIDES 20

typedef enum {
    TILE_PLAIN = 0,
    TILE_BLOCKED,
} Tile;

typedef struct {
    int id;
    Tile tiles[MAP_H][MAP_W]; /* tiles[y][x] */
} Map;

typedef enum {
    UNIT_ASSAULT = 0,
    UNIT_SNIPER,
    UNIT_TYPE_COUNT,
} UnitType;

typedef struct {
    const char *name; /* 協定裡用的名字，例如 "ASSAULT" */
    int max_hp;
    int range;
    int dmg;
    int need_base;   /* 命中門檻 = need_base + need_per_tile × 距離 */
    int need_per_tile;
} UnitStats;

extern const UnitStats UNIT_STATS[UNIT_TYPE_COUNT];

typedef struct {
    int id;
    int owner_seat;
    UnitType type;
    int x, y;
    int hp;   /* ≤ 0 表示陣亡 */
    int done; /* 本回合行動過了 */
} Unit;

typedef struct {
    Map map;
    int round;       /* 目前是第幾回合，從 1 開始 */
    int turn_seat;   /* 輪到哪一席啟動 */
    int active_unit; /* -1 表示沒有啟動中的隊員 */
    int ap;          /* 啟動中隊員剩下的行動點 */
    int score[NUM_SEATS];
    Unit units[NUM_UNITS];
    uint32_t last_seq; /* 最後套用的事件流水號 */
    int over;          /* 對局已結束 */
    int winner_seat;   /* over 時有效；-1 表示平手 */
} GameState;

typedef enum {
    EV_ACTIVATE = 0,
    EV_MOVE,
    EV_SHOT,
    EV_END_ACT,
    EV_ROUND,
    EV_GAME_OVER,
} EventType;

typedef enum {
    OVER_WIPEOUT = 0,
    OVER_ROUNDS,
    OVER_SURRENDER,
    OVER_DISCONNECT,
} OverReason;

typedef struct {
    EventType type;
    uint32_t seq;
    int unit;                  /* ACTIVATE / MOVE / END_ACT / SHOT 的 attacker */
    int x, y;                  /* MOVE */
    int target;                /* SHOT */
    int roll, need, hit, dmg;  /* SHOT：roll 與 dmg 由 server 決定 */
    int round, score0, score1; /* ROUND：剛結束的回合與結算後的分數 */
    int winner_seat;           /* GAME_OVER；-1 表示平手 */
    OverReason reason;         /* GAME_OVER */
} Event;

/* 錯誤代碼，對應協定的 ERR <code> */
typedef enum {
    OK = 0,
    E_PARSE,
    E_BAD_STATE,
    E_NOT_YOUR_TURN,
    E_NO_AP,
    E_OUT_OF_RANGE,
    E_BLOCKED,
    E_BAD_TARGET,
    E_ALREADY_DONE,
    E_NO_SUCH_ROOM,
    E_ROOM_FULL,
} ErrCode;

const char *err_name(ErrCode e);
const char *over_reason_name(OverReason r);

/* 地圖檔：MAP_H 行、每行 MAP_W 個字元，'.' 平原、'#' 不可通行；';' 開頭是註解 */
int map_load(Map *m, int id, const char *path);

/* 開局狀態：每席 2 突擊 + 2 狙擊，席位 0 在最左欄、席位 1 在最右欄 */
void game_init(GameState *g, const Map *m);

/* ---- 查詢（純函式） ---- */
int seat_of_unit(int unit_id);
int unit_alive(const Unit *u);
int distance(int x1, int y1, int x2, int y2);
int in_bounds(int x, int y);
int tile_free(const GameState *g, int x, int y); /* 在地圖內、可通行、沒有活著的單位 */
int can_activate_any(const GameState *g, int seat);
int game_round_over(const GameState *g);      /* 雙方都沒有可啟動的隊員 */
int seat_wiped_out(const GameState *g, int seat);
int shot_need(const GameState *g, int attacker, int target);
void round_scores(const GameState *g, int score[NUM_SEATS]); /* PoC：擊殺數 */

/* ---- 驗證：seat 是送指令的那一方 ---- */
ErrCode validate_activate(const GameState *g, int seat, int unit);
ErrCode validate_move(const GameState *g, int seat, int unit, int x, int y);
ErrCode validate_shoot(const GameState *g, int seat, int unit, int target);
ErrCode validate_end(const GameState *g, int seat, int unit);

/* 套用事件。不做驗證：事件一定是 server 驗證過才送出的。 */
void apply_event(GameState *g, const Event *ev);

#endif
