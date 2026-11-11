/* session.h — client 的本地狀態與流程（不碰 socket、不碰畫面）
 *
 * 畫面（文字模式或 raylib）只做兩件事：
 *   1. 把 server 送來的每一行交給 session_handle_line
 *   2. 玩家操作時呼叫 session_activate / session_move / ...
 * 送出前先用共用規則模組在本地檢查，不合法就不送，只更新 status 告訴玩家原因。
 * 要送出的指令透過 SendFn 交出去，所以這一層可以不接網路直接測。
 */
#ifndef SESSION_H
#define SESSION_H

#include "game.h"
#include "protocol.h"

typedef enum {
    PH_HELLO = 0, /* 已連線，等 WELCOME */
    PH_LOBBY,
    PH_ROOM,      /* 在房間裡等開戰 */
    PH_PLAYING,
    PH_OVER,
    PH_RECONNECTING, /* 對局中斷線，正在重連 */
    PH_CLOSED,    /* 連線中斷 */
} Phase;

typedef void (*SendFn)(void *ctx, const Cmd *c);

#define SESSION_LOG_LINES 8
#define PING_INTERVAL 3 /* 秒 */
#define SESSION_FXQ 32

typedef struct {
    Phase phase;
    char name[PROTO_MAX_NAME];
    int player_id;
    char token[PROTO_TOKEN_LEN]; /* WELCOME 給的，重連時帶回去 */
    int rejoining;               /* 送了 RECONNECT，等 server 把房間與快照送回來 */
    int retry_reconnect;         /* server 說舊連線還在，要稍後再試 */
    int room_id;
    int seat;
    char opponent[PROTO_MAX_NAME];
    int room_n;                  /* 大廳：等人加入的房間（server 的 ROOMS） */
    int room_ids[PROTO_MAX_ROOMS];
    char room_host[PROTO_MAX_ROOMS][PROTO_MAX_NAME];
    long last_list;              /* 上次要房間列表的時間（秒） */
    int ready_sent;
    Faction faction[NUM_SEATS]; /* 房間裡雙方選的陣營（server 的 FACTION 訊息） */
    GameMode mode;              /* 房間的勝利條件（server 的 MODE 訊息）；開戰後看 g.mode */

    GameState g;
    Map map;
    int awaiting_sync; /* 送了 SYNC，等 SNAPSHOT；這段期間的事件先丟掉 */
    int turn_limit;    /* 每次啟動的限時（秒）；0 表示不計時 */
    long long turn_deadline_ms; /* 這次啟動的期限（本機時鐘） */
    int pending;       /* 送了對局指令還沒收到結果；這段期間不讓玩家再操作 */

    char status[128];  /* 給畫面顯示的一行提示 */
    char log[SESSION_LOG_LINES][96]; /* 最近的事件，log[0] 最新 */
    int log_n;
    int last_shot_target; /* 最近一次被攻擊的隊員，畫面可以拿來閃一下；-1 表示沒有 */
    /* 最近一次攻擊，給畫面播特效：fx_serial 每次攻擊加 1，畫面看到變了就播一次 */
    int fx_serial;
    int fx_from, fx_to, fx_hit, fx_melee;
    int fx_charge;              /* 這次攻擊是衝鋒 */
    int fx_roll, fx_roll2;      /* d20；fx_roll2 是優勢或劣勢的第二顆，沒有就是 0 */
    int fx_need, fx_dmg;
    int fx_mode;                /* +1 優勢、-1 劣勢、0 一般 */
    /* 最近一次回合結算 */
    int round_serial;
    int round_done;              /* 剛結束的是第幾回合 */
    int round_gain[NUM_SEATS];   /* 這回合各拿幾分 */
    /* 最近一次治療 */
    int heal_serial;
    int heal_target, heal_amount;
    int changed;          /* 狀態有變，畫面要重畫；畫面畫完自己清 0 */
    /* 給畫面播特效與音效的事件流：每套用一個對局事件就推一筆；畫面記住自己看到第幾筆 */
    struct {
        Event ev;
        int skill;          /* EV_SKILL 時是哪個技能 */
        int ox, oy;         /* 事件主角在套用前的位置（移動的起點、自爆的位置） */
        unsigned died;      /* 這個事件讓哪些隊員倒下（bit i = 隊員 i） */
    } fxq[SESSION_FXQ];
    unsigned fxq_n;       /* 總共推過幾筆；第 k 筆在 fxq[k % SESSION_FXQ] */

    long last_ping;
    SendFn send;
    void *send_ctx;
} Session;

void session_init(Session *s, const Map *map, const char *name, SendFn send, void *ctx);
/* 連上之後呼叫：送 HELLO */
void session_start(Session *s, long now);
void session_handle_line(Session *s, const char *line);
/* 每一幀呼叫：定時送 PING */
void session_tick(Session *s, long now);
/* 連線斷了：對局中而且拿過 token 就進入重連狀態並回傳 1，否則回傳 0 */
int session_closed(Session *s);
/* 重新連上之後呼叫：送 RECONNECT */
void session_reconnect_start(Session *s, long now);
/* 重連失敗（超過時限或 server 說沒有這個對局） */
void session_give_up(Session *s);
/* 這次啟動還剩幾秒；不計時回傳 -1 */
int session_time_left(const Session *s);

/* 大廳與房間 */
void session_create_room(Session *s);
void session_create_ai_room(Session *s); /* 對電腦 */
void session_join_room(Session *s, int room_id);
void session_ready(Session *s);
void session_leave(Session *s);
void session_sync(Session *s);

/* 對局操作：本地驗證通過才送出，回傳驗證結果 */
ErrCode session_activate(Session *s, int unit);
ErrCode session_move(Session *s, int x, int y);
ErrCode session_shoot(Session *s, int target);
ErrCode session_melee(Session *s, int target);
ErrCode session_charge(Session *s, int target, int x, int y);
ErrCode session_aim(Session *s);
ErrCode session_heal(Session *s, int target);
ErrCode session_mark(Session *s, int target);
ErrCode session_skill(Session *s, int target); /* 其他陣營的技能；不需要對象給 -1 */
ErrCode session_pass(Session *s);              /* 放棄這次反擊 */
void session_pick_faction(Session *s, Faction f);
void session_pick_mode(Session *s, GameMode mode);
ErrCode session_end(Session *s);
/* 衝鋒要站的位置：目標旁邊走得到、花費最少的格子；找不到回傳 0 */
int session_charge_spot(const Session *s, int target, int *x, int *y);

/* 畫面用的查詢 */
int session_my_turn(const Session *s);     /* 輪到我、而且沒有在等 server */
int session_can_act(const Session *s);     /* 我有隊員正在啟動 */
const char *session_phase_name(Phase p);

#endif
