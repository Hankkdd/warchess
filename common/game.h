/* game.h — 共用規則模組（client 與 server 都編譯進去）
 *
 * 規則只寫一份：
 *   - validate_*：這個動作合不合法（client 送出前擋、server 收到後再驗）
 *   - apply_event：事件套用後的狀態（兩邊用同一份程式碼，結果才會一致）
 *   - 其他查詢：移動花費、命中門檻、優勢劣勢、據點歸屬……都只看狀態、沒有隨機性
 * 擲骰不在這裡，只在 server（server/match.c）。
 *
 * 完整規則見 docs/design.md「遊戲規則」。摘要：
 *   - 每次啟動 2 點行動點；移動、射擊、近戰、技能各花 1 點（衝鋒花 2 點）
 *   - 移動：一次可走到移動力以內的任何格子，花費依地形（平原 1、森林 2、山地 3，河流不能走）
 *   - 攻擊：擲 d20 ≥ 門檻就命中，再擲傷害；目標站在森林或山地，射擊方劣勢（擲兩次取低）
 *     目標被偵察兵標記時，攻擊方優勢（擲兩次取高）；兩者同時成立就互相抵銷
 *   - 技能：衝鋒（突擊）、瞄準（狙擊）、治療（醫療）、標記（偵察）
 *   - 每回合結束時，據點周圍（距離 ≤ 1）活著的隊員比較多的一方佔領，每個據點得 1 分
 *   - 5 回合後比總分；一方全滅提前結束
 */
#ifndef GAME_H
#define GAME_H

#include <stdint.h>

#define MAP_W 11
#define MAP_H 7
#define NUM_SEATS 2
#define UNITS_PER_SEAT 4
#define NUM_UNITS (NUM_SEATS * UNITS_PER_SEAT) /* 席位 0 → 0–3，席位 1 → 4–7 */
#define MAX_OBJECTIVES 3
#define MAX_ROUNDS 5
#define AP_PER_ACTIVATION 2
#define DICE_SIDES 20
#define CHARGE_EXTRA_MOVE 2
#define TURN_SECONDS 45   /* 每次啟動（含選人）的時間限制，server 可以用 -T 改 */

typedef enum {
    TILE_PLAIN = 0,
    TILE_FOREST,
    TILE_MOUNTAIN,
    TILE_RIVER,
    TILE_TYPE_COUNT,
} Tile;

typedef struct {
    int id;
    Tile tiles[MAP_H][MAP_W]; /* tiles[y][x] */
    int obj_n;
    int obj_x[MAX_OBJECTIVES], obj_y[MAX_OBJECTIVES];
    int spawn_x[NUM_SEATS][UNITS_PER_SEAT], spawn_y[NUM_SEATS][UNITS_PER_SEAT];
} Map;

typedef enum {
    UNIT_ASSAULT = 0,
    UNIT_SNIPER,
    UNIT_MEDIC,
    UNIT_SCOUT,
    UNIT_TYPE_COUNT,
} UnitType;

/* 傷害骰：n 顆 sides 面骰加上 bonus */
typedef struct {
    int n, sides, bonus;
} Dice;

typedef struct {
    const char *name;  /* 協定裡用的名字，例如 "ASSAULT" */
    const char *label; /* 畫面上的中文名稱 */
    int max_hp;
    int move;
    int range;
    int shoot_need; /* 射擊門檻 = shoot_need + 距離 / 2 */
    Dice shoot_dmg;
    int melee_need;
    Dice melee_dmg;
} UnitStats;

extern const UnitStats UNIT_STATS[UNIT_TYPE_COUNT];
extern const Dice HEAL_DICE;                     /* 治療回復量 */
extern const int TILE_MOVE_COST[TILE_TYPE_COUNT]; /* 0 表示不能走 */

typedef struct {
    int id;
    int owner_seat;
    UnitType type;
    int x, y;
    int hp;     /* ≤ 0 表示陣亡 */
    int done;   /* 本回合行動過了 */
    int marked; /* 被偵察兵標記，到回合結束 */
} Unit;

typedef struct {
    Map map;
    int round;       /* 目前是第幾回合，從 1 開始 */
    int turn_seat;   /* 輪到哪一席啟動 */
    int active_unit; /* -1 表示沒有啟動中的隊員 */
    int ap;          /* 啟動中隊員剩下的行動點 */
    int moved;       /* 啟動中隊員這次啟動移動過 */
    int aimed;       /* 啟動中的狙擊手已經瞄準 */
    int score[NUM_SEATS];
    Unit units[NUM_UNITS];
    uint32_t last_seq; /* 最後套用的事件流水號 */
    int over;          /* 對局已結束 */
    int winner_seat;   /* over 時有效；-1 表示平手 */
} GameState;

typedef enum {
    EV_ACTIVATE = 0,
    EV_MOVE,
    EV_ATTACK,
    EV_CHARGE, /* 衝鋒：移動加近戰一次套用，花 2 點 */
    EV_HEAL,
    EV_AIM,
    EV_MARK,
    EV_END_ACT,
    EV_TIMEOUT, /* 回合逾時：unit 的行動直接結束（還沒啟動的也算行動過） */
    EV_ROUND,
    EV_GAME_OVER,
} EventType;

typedef enum {
    ATK_SHOOT = 0,
    ATK_MELEE,
} AttackKind;

typedef enum {
    OVER_WIPEOUT = 0,
    OVER_ROUNDS,
    OVER_SURRENDER,
    OVER_DISCONNECT,
} OverReason;

typedef struct {
    EventType type;
    uint32_t seq;
    int unit;                  /* 做動作的隊員 */
    int x, y;                  /* MOVE / CHARGE 的目的地 */
    int target;                /* ATTACK / CHARGE / HEAL / MARK */
    AttackKind kind;           /* ATTACK（CHARGE 一定是近戰） */
    int roll, roll2;           /* ATTACK / CHARGE：d20；roll2 是優勢或劣勢時的第二顆，沒有就是 0 */
    int need, hit, dmg;        /* ATTACK / CHARGE：門檻、是否命中、傷害（已含瞄準加倍） */
    int amount;                /* HEAL：回復量 */
    int round, score0, score1; /* ROUND：剛結束的回合與結算後的總分 */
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

/* 地圖檔格式見 maps/map01.txt 開頭的說明 */
int map_load(Map *m, int id, const char *path);

/* 開局狀態：每席突擊、狙擊、醫療、偵察各一，放在地圖的出生點 */
void game_init(GameState *g, const Map *m);

/* ---- 查詢（純函式） ---- */
int seat_of_unit(int unit_id);
int unit_alive(const Unit *u);
int distance(int x1, int y1, int x2, int y2);
int in_bounds(int x, int y);
int unit_at(const GameState *g, int x, int y); /* 活著的單位編號，沒有就 -1 */
int tile_free(const GameState *g, int x, int y); /* 在地圖內、可以走、沒有活著的單位 */
int tile_is_cover(const GameState *g, int x, int y);
/* 從 unit 現在的位置走到 (x,y) 的最小花費（其他單位會擋路）；走不到回傳 -1 */
int move_cost(const GameState *g, int unit, int x, int y);
int can_activate_any(const GameState *g, int seat);
int game_round_over(const GameState *g); /* 雙方都沒有可啟動的隊員 */
int seat_wiped_out(const GameState *g, int seat);
/* 逾時時要結束誰：有啟動中的隊員就是他，不然是輪到的一方第一名可以啟動的隊員 */
int timeout_unit(const GameState *g);
int objective_owner(const GameState *g, int i); /* 據點 i 現在由哪一席佔領，-1 表示沒有 */
/* 攻擊門檻（含距離）；mode 回傳 +1 優勢、-1 劣勢、0 一般 */
int attack_need(const GameState *g, int attacker, int target, AttackKind kind);
int attack_mode(const GameState *g, int attacker, int target, AttackKind kind);
/* 這一回合結算後的總分 */
void round_scores(const GameState *g, int score[NUM_SEATS]);

/* ---- 驗證：seat 是送指令的那一方 ---- */
ErrCode validate_activate(const GameState *g, int seat, int unit);
ErrCode validate_move(const GameState *g, int seat, int unit, int x, int y);
ErrCode validate_shoot(const GameState *g, int seat, int unit, int target);
ErrCode validate_melee(const GameState *g, int seat, int unit, int target);
/* 衝鋒：突擊兵用整次啟動（2 點）走到 (x,y)（移動力 +2），再對相鄰的 target 近戰 */
ErrCode validate_charge(const GameState *g, int seat, int unit, int target, int x, int y);
ErrCode validate_aim(const GameState *g, int seat, int unit);
ErrCode validate_heal(const GameState *g, int seat, int unit, int target);
ErrCode validate_mark(const GameState *g, int seat, int unit, int target);
ErrCode validate_end(const GameState *g, int seat, int unit);

/* 套用事件。不做驗證：事件一定是 server 驗證過才送出的。 */
void apply_event(GameState *g, const Event *ev);

#endif
