/* game.h — 共用規則模組（client 與 server 都編譯進去）
 *
 * 草稿：結構與函式宣告要在 11/11 三人一起定稿，下面只先放設計文件已經定下的部分。
 * 規則只寫一份：「合不合法」(validate_*) 和「事件套用後的狀態」(apply_event) 都在這裡。
 * 擲骰不在這裡，只在 server。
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
    /* TODO(11/11)：兵種清單與數值 */
} UnitType;

typedef struct {
    int id;
    int owner_seat;
    UnitType type;
    int x, y;
    int hp;
    int done; /* 本回合行動過了 */
} Unit;

typedef struct {
    Map map;
    int round;
    int turn_seat;   /* 輪到哪一席啟動 */
    int active_unit; /* -1 表示沒有啟動中的隊員 */
    int ap;          /* 啟動中隊員剩下的行動點 */
    int score[NUM_SEATS];
    Unit units[NUM_UNITS];
    uint32_t last_seq; /* 最後套用的事件流水號 */
} GameState;

typedef enum {
    EV_ACTIVATE,
    EV_MOVE,
    EV_SHOT,
    EV_END_ACT,
    EV_ROUND,
    EV_GAME_OVER,
} EventType;

typedef struct {
    EventType type;
    uint32_t seq;
    int unit;   /* ACTIVATE / MOVE / END_ACT / SHOT 的 attacker */
    int x, y;   /* MOVE */
    int target; /* SHOT */
    int roll, need, hit, dmg; /* SHOT：隨機結果由 server 決定 */
    int round, score0, score1; /* ROUND */
    int winner_seat;           /* GAME_OVER */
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

/* 地圖檔：MAP_H 行、每行 MAP_W 個字元，'.' 平原、'#' 不可通行 */
int map_load(Map *m, int id, const char *path);

void game_init(GameState *g, const Map *m);

/* TODO(11/11)：validate_activate / validate_move / validate_shoot / validate_end 的簽名 */

/* client 與 server 都用這個套用事件，兩邊結果才會一致 */
void apply_event(GameState *g, const Event *ev);

#endif
