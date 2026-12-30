/* game.h — 共用規則模組（client 與 server 都編譯進去）
 *
 * 規則只寫一份：
 *   - validate_*：這個動作合不合法（client 送出前擋、server 收到後再驗）
 *   - apply_event：事件套用後的狀態（兩邊用同一份程式碼，結果才會一致）
 *   - 其他查詢：移動花費、命中門檻、優勢劣勢、技能範圍……都只看狀態、沒有隨機性
 * 擲骰不在這裡，只在 server（server/match.c）。
 *
 * 規則是第三版（柏德之門風格，完整設計見 docs/rules_v3.md）：
 *   - 每次啟動：移動（可以拆成動作前後兩段）＋ 一個動作（基本攻擊或兩個技能之一）
 *   - 命中：d20 + 攻擊加值 ≥ 目標 AC；擲 1 沒中、擲 20 爆擊；優勢、劣勢擲兩顆取高／取低
 *   - 離開敵人身邊會被藉機攻擊
 *   - 技能有冷卻（回合數），狀態有倒地、著火、中毒、減速、定身、隱身、嘲諷……
 *   - 勝利條件：斬首（殺指揮官）或殲滅（全滅）；6 回合後比擊殺分
 */
#ifndef GAME_H
#define GAME_H

#include <stdint.h>

#define MAP_W 13
#define MAP_H 9
#define NUM_SEATS 2
#define UNITS_PER_SEAT 8                       /* 每一席最多幾名；實際人數看陣營 */
#define NUM_UNITS (NUM_SEATS * UNITS_PER_SEAT) /* 席位 0 → 0–7，席位 1 → 8–15 */
#define MAX_OBJECTIVES 4                       /* 地圖檔裡的據點（第二版起沒有計分，只留在地圖上） */
#define MAX_ROUNDS 6                           /* 打滿還沒分出勝負就比擊殺分 */
#define DICE_SIDES 20                          /* 命中擲 d20 */
#define TURN_SECONDS 45                        /* 每次啟動（含選人）的時間限制，server 可以用 -T 改 */
#define SKILL_SLOTS 2                          /* 每個兵種兩個技能 */
#define DOT_DAMAGE 2                           /* 著火、中毒每次啟動開始時扣的血 */
#define PUSH_DAMAGE 2                          /* 被推去撞牆、撞人時受的傷害 */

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
    /* 出生點：靠中線的排前面；席位 1 的第 i 個是席位 0 第 i 個的對稱點 */
    int spawn_x[NUM_SEATS][UNITS_PER_SEAT], spawn_y[NUM_SEATS][UNITS_PER_SEAT];
} Map;

typedef enum {
    FAC_KINGDOM = 0, /* 王國遊騎隊 */
    FAC_DWARF,       /* 矮人鐵衛 */
    FAC_GREENSKIN,   /* 綠皮戰幫 */
    FAC_PLAGUE,      /* 腐沼教團 */
    FACTION_COUNT,
} Faction;

typedef enum {
    /* 王國遊騎隊 */
    U_SWORDSMAN = 0,
    U_LONGBOW,
    U_PRIEST,
    U_RANGER,
    /* 矮人鐵衛 */
    U_DW_CAPTAIN,
    U_DW_SHIELD,
    U_DW_GUNNER,
    U_DW_RUNESMITH,
    U_DW_BERSERKER, /* 第三版不在陣容裡（協定裡的名字還認得） */
    /* 綠皮戰幫 */
    U_GS_WARBOSS,
    U_GS_GOBLIN,
    U_GS_AXE,
    U_GS_SPEAR, /* 不在陣容裡 */
    U_GS_TROLL,
    U_GS_SHAMAN,
    /* 腐沼教團 */
    U_PL_PRIEST,
    U_PL_HULK,
    U_PL_BANNER, /* 不在陣容裡 */
    U_PL_ARCHER,
    U_PL_LEECH, /* 不在陣容裡 */
    U_PL_ASSASSIN,
    UNIT_TYPE_COUNT,
} UnitType;

/* ---- 技能 ---- */
typedef enum {
    SK_NONE = 0,
    /* 王國 */
    SK_SHIELD_BASH, /* 劍士：盾擊，近戰命中後推退 2 格並倒地 */
    SK_TAUNT,       /* 劍士：嘲諷，2 格內的敵人下次攻擊只能打劍士 */
    SK_FIRE_ARROW,  /* 長弓手：火焰箭，命中後目標著火 */
    SK_PIERCE_SHOT, /* 長弓手：穿透箭，直線上所有人各擲一次命中 */
    SK_HEAL,        /* 牧師：治療 */
    SK_HOLY_LIGHT,  /* 牧師：聖光，十字範圍傷敵、補己 */
    SK_MARK,        /* 遊俠：標記 */
    SK_TUMBLE,      /* 遊俠：翻滾，移動不被藉機攻擊並隱身 */
    /* 矮人 */
    SK_QUAKE,       /* 鐵衛隊長：震地，周圍敵人倒地 */
    SK_COMMAND,     /* 鐵衛隊長：號令，隊友下次攻擊命中、傷害 +2 */
    SK_SHIELD_WALL, /* 盾衛：盾牆，AC +3，相鄰隊友被射擊時劣勢 */
    SK_GUARD,       /* 盾衛：守備，敵人走進相鄰格就被藉機攻擊 */
    SK_BLAST,       /* 火銃手：爆破彈，範圍傷害並著火 */
    SK_SCATTER,     /* 火銃手：散彈，前方錐形傷害並推退 */
    SK_FROST,       /* 符文匠：冰霜符文，範圍減速 */
    SK_THUNDER,     /* 符文匠：雷擊符文，單體重擊 */
    /* 綠皮 */
    SK_WARCRY,     /* 戰酋：戰嚎，附近隊友移動 +2、命中 +1 */
    SK_RUSH,       /* 戰酋：蠻衝，直線衝撞第一個敵人並推退 */
    SK_THROW_AXE,  /* 斧手：擲斧 */
    SK_FRENZY,     /* 斧手：狂暴，近戰多擲一顆 d6，自己受傷 */
    SK_OIL,        /* 哥布林：丟油罐，範圍內的人滑倒（第三階段改成油面） */
    SK_EXPLODE,    /* 哥布林：自爆 */
    SK_THROW_ROCK, /* 巨魔：擲石 */
    SK_HURL,       /* 巨魔：抓扔，把相鄰敵人丟出 2 格 */
    SK_FIREBALL,   /* 薩滿：綠火球，範圍傷害並著火 */
    SK_CHAIN,      /* 薩滿：閃電鏈 */
    /* 腐沼 */
    SK_MIASMA,      /* 疫病醫生：毒霧，範圍中毒 */
    SK_ROT_HEAL,    /* 疫病醫生：腐化治療 */
    SK_VOMIT,       /* 巨漢：嘔吐，前方錐形中毒 */
    SK_DEVOUR,      /* 巨漢：吞噬，近戰並回血 */
    SK_STEALTH,     /* 刺客：潛行，隱身 */
    SK_BACKSTAB,    /* 刺客：背刺，隱身時傷害骰擲兩次 */
    SK_POISON_RAIN, /* 毒箭手：毒雨，範圍傷害並中毒 */
    SK_PIN,         /* 毒箭手：定身箭 */
    SKILL_COUNT,
} SkillId;

typedef enum {
    TGT_SELF = 0, /* 對自己（範圍以自己為中心） */
    TGT_ALLY,     /* 一名隊友（可以是自己） */
    TGT_ENEMY,    /* 一名敵人 */
    TGT_TILE,     /* 一格（範圍技能的中心） */
    TGT_LINE,     /* 跟自己同一列或同一行的一格（決定方向） */
} SkillTarget;

typedef enum {
    AREA_ONE = 0, /* 只有目標 */
    AREA_R1,      /* 目標格加周圍 8 格 */
    AREA_CROSS,   /* 目標格加上下左右 */
    AREA_LINE,    /* 從自己往目標方向的直線，長度 = 射程 */
    AREA_CONE,    /* 往目標方向（相鄰格）的錐形：前方 3 格寬、2 格深 */
    AREA_AROUND1, /* 自己周圍 8 格 */
    AREA_AROUND2, /* 自己周圍 2 格內（上下左右走 2 步內） */
} SkillArea;

typedef struct {
    const char *name;  /* 協定、測試用的名字 */
    const char *label; /* 中文名稱 */
    const char *desc;  /* 說明（畫面用） */
    int cooldown;      /* 用過之後幾回合不能再用 */
    SkillTarget target;
    int range;         /* 目標最遠幾格（上下左右的步數）；TGT_SELF 填 0 */
    SkillArea area;
    int affects;       /* 範圍內影響誰：1 敵人、2 隊友、3 都會 */
} SkillInfo;

extern const SkillInfo SKILLS[SKILL_COUNT];

/* ---- 狀態 ---- */
typedef enum {
    ST_PRONE = 0, /* 倒地：近戰打你有優勢、射擊打你有劣勢；下次啟動花一半移動力起身 */
    ST_BURN,      /* 著火：每次啟動開始時受 DOT_DAMAGE，值是剩幾次 */
    ST_POISON,    /* 中毒：每次啟動開始時受 DOT_DAMAGE，命中 −2，值是剩幾次 */
    ST_SLOW,      /* 減速：移動力 −2，值是剩幾次啟動 */
    ST_ROOT,      /* 定身：下次啟動不能移動 */
    ST_HIDDEN,    /* 隱身：不能被選為目標；下次攻擊有優勢，攻擊後現身；值是剩幾回合 */
    ST_TAUNT,     /* 被嘲諷：值是嘲諷者編號 + 1；下次攻擊得打他（打得到的話） */
    ST_MARK,      /* 被標記：被攻擊時對方優勢，到回合結束 */
    ST_WALL,      /* 盾牆：AC +3，相鄰隊友被射擊時射擊方劣勢；到自己下次啟動 */
    ST_GUARD,     /* 守備：敵人走進相鄰格就被藉機攻擊；到自己下次啟動 */
    ST_BUFF,      /* 號令：下次攻擊命中 +2、傷害 +2；用掉或回合結束就沒了 */
    ST_RALLY,     /* 戰嚎：移動 +2、命中 +1，到回合結束 */
    ST_COUNT,
} Status;

const char *status_label(Status s); /* 中文名稱，例如「倒地」 */

/* 傷害骰：n 顆 sides 面骰加上 bonus */
typedef struct {
    int n, sides, bonus;
} Dice;

typedef struct {
    const char *name;  /* 協定裡用的名字，例如 "SWORDSMAN" */
    const char *label; /* 畫面上的中文名稱 */
    Faction faction;
    int max_hp;
    int move;
    int range; /* 基本攻擊是射擊時的射程；0 表示基本攻擊是近戰 */
    Dice dmg;  /* 基本攻擊的傷害 */
    int atk;   /* 攻擊加值：d20 + atk ≥ 目標 AC 就命中 */
    int ac;    /* 護甲值 */
    int ctrl;  /* 2 精英、1 雜兵、0 消耗品（畫面上的分級） */
    SkillId skills[SKILL_SLOTS];
} UnitStats;

typedef struct {
    const char *name;  /* 協定裡用的名字 */
    const char *label; /* 中文名稱 */
    int count;
    UnitType roster[UNITS_PER_SEAT]; /* 固定陣容 */
} FactionInfo;

extern const UnitStats UNIT_STATS[UNIT_TYPE_COUNT];
extern const char *const UNIT_DESC[UNIT_TYPE_COUNT];  /* 兵種定位的說明（畫面用） */
extern const char *const FACTION_DESC[FACTION_COUNT]; /* 陣營特性的說明（畫面用） */
extern const FactionInfo FACTIONS[FACTION_COUNT];
extern const int TILE_MOVE_COST[TILE_TYPE_COUNT]; /* 0 表示不能走 */
extern const int KILL_VALUE[UNIT_TYPE_COUNT];     /* 擊殺分：每個陣營全滅的總值都是 8 */

typedef struct {
    int present; /* 這個位置有沒有隊員（人少的陣營後面幾格是空的） */
    int id;
    int owner_seat;
    UnitType type;
    int x, y;
    int hp;       /* ≤ 0 表示陣亡 */
    int done;     /* 本回合行動過了 */
    int reacted;  /* 本回合藉機攻擊過了（一回合一次；守備觸發的不算） */
    int cd[SKILL_SLOTS]; /* 技能還要冷卻幾回合；0 表示可以用 */
    int st[ST_COUNT];    /* 狀態，意義見 Status */
} Unit;

/* 勝利條件（開房間時選） */
typedef enum {
    MODE_DECAP = 0, /* 斬首：殺掉對方指揮官或全滅就贏 */
    MODE_WIPE,      /* 殲滅：全滅才贏 */
    MODE_COUNT
} GameMode;

typedef struct {
    Map map;
    Faction faction[NUM_SEATS];
    int round;       /* 目前是第幾回合，從 1 開始 */
    int turn_seat;   /* 輪到哪一席 */
    int active_unit; /* -1 表示沒有啟動中的隊員 */
    int move_left;   /* 啟動中隊員還能走多少（移動可以拆成動作前後兩段） */
    int acted;       /* 啟動中隊員這次做過動作了（攻擊或技能） */
    int score[NUM_SEATS]; /* 保留給之後的計分方式；目前分數只有擊殺分 */
    GameMode mode;
    int quota;  /* 這一輪輪到的一方還能連續啟動幾名（人多的一方一輪動多人，雙方差不多同時動完） */
    int expect; /* 後面還有幾則事件會接著來（技能的效果、藉機攻擊）；不進快照，見 apply_event */
    Unit units[NUM_UNITS];
    uint32_t last_seq; /* 最後套用的事件流水號 */
    int over;          /* 對局已結束 */
    int winner_seat;   /* over 時有效；-1 表示平手 */
} GameState;

typedef enum {
    EV_ACTIVATE = 0,
    EV_MOVE,
    EV_ATTACK, /* 基本攻擊或藉機攻擊（attacker 不是啟動中的隊員就是藉機攻擊） */
    EV_REACT,  /* 移動前的藉機攻擊：unit 要走到 (x,y)，後面接 amount 則藉機攻擊，然後才是 EV_MOVE */
    EV_SKILL,  /* unit 用了技能 aux（第幾個，0/1），目標格 (x,y)；後面接 amount 則 EV_EFFECT */
    EV_EFFECT, /* 技能的一個效果，見 EffectKind */
    EV_END_ACT,
    EV_TIMEOUT, /* 回合逾時：unit 的行動直接結束（還沒啟動的也算行動過） */
    EV_ROUND,
    EV_GAME_OVER,
} EventType;

typedef enum {
    EFF_HIT = 0, /* 擲命中：target 受 roll/roll2/need/hit，命中就受 dmg */
    EFF_DAMAGE,  /* target 直接受 amount 傷害 */
    EFF_HEAL,    /* target 回 amount 血（不超過上限），並解除中毒、著火 */
    EFF_STATUS,  /* target 的狀態 aux 設成 amount（0 表示解除） */
    EFF_MOVE,    /* target 移到 (x,y)（推退、翻滾、衝鋒、被丟出去） */
} EffectKind;

typedef enum {
    ATK_SHOOT = 0,
    ATK_MELEE,
} AttackKind;

typedef enum {
    OVER_WIPEOUT = 0,
    OVER_ROUNDS,
    OVER_SURRENDER,
    OVER_DISCONNECT,
    OVER_COMMANDER, /* 斬首模式：指揮官陣亡 */
} OverReason;

typedef struct {
    EventType type;
    uint32_t seq;
    int unit;                  /* 做動作的隊員 */
    int x, y;                  /* MOVE、REACT 的目的地；SKILL 的目標格；EFFECT 的 MOVE 目的地 */
    int target;                /* ATTACK、EFFECT 的對象 */
    AttackKind kind;           /* ATTACK */
    int roll, roll2;           /* d20；roll2 是優勢或劣勢時的第二顆，沒有就是 0 */
    int need, hit, dmg;        /* 要擲到幾以上、是否命中（擲 20 一定命中而且爆擊）、傷害（已含所有加成與減免） */
    int amount;                /* REACT、SKILL：後面接幾則事件；EFFECT：數值 */
    int aux;                   /* SKILL：第幾個技能；EFFECT：EffectKind 之外的參數（STATUS 的狀態） */
    int effect;                /* EFFECT：EffectKind */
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
int faction_from_name(const char *name); /* 找不到回傳 -1 */
const char *mode_name(GameMode m);       /* 協定用的名字 DECAP / WIPE */
const char *mode_label(GameMode m);      /* 中文：斬首 / 殲滅 */
int mode_from_name(const char *name);    /* 找不到回傳 -1 */
const char *unit_glyph(UnitType t);      /* 兵種名稱的第一個字，畫面上當代號用，例如「劍」 */

/* 地圖檔格式見 maps/map01.txt 開頭的說明 */
int map_load(Map *m, int id, const char *path);

/* 開局狀態：雙方照陣營的固定陣容放在出生點 */
void game_init(GameState *g, const Map *m, Faction f0, Faction f1);

/* ---- 查詢（純函式） ---- */
int seat_of_unit(int unit_id);
int unit_alive(const Unit *u); /* 有這個隊員而且還活著 */
const UnitStats *stats_of(const Unit *u);
SkillId unit_skill(const Unit *u, int slot);
int distance(int x1, int y1, int x2, int y2);  /* 上下左右的步數 */
int chebyshev(int x1, int y1, int x2, int y2); /* 含斜角的格數 */
int in_bounds(int x, int y);
int unit_at(const GameState *g, int x, int y); /* 活著的單位編號，沒有就 -1 */
int tile_free(const GameState *g, int x, int y);
int tile_is_cover(const GameState *g, int x, int y);
int move_budget(const GameState *g, int unit); /* 這次啟動一開始能走多少 */
int move_cost(const GameState *g, int unit, int x, int y); /* 走不到回傳 -1 */
int can_activate_any(const GameState *g, int seat);
int game_round_over(const GameState *g);
int seat_wiped_out(const GameState *g, int seat);
int timeout_unit(const GameState *g); /* 逾時要結束誰 */
int is_commander(UnitType t);         /* 各陣營的指揮官：劍士、鐵衛隊長、戰酋、疫病醫生 */
int commander_of(const GameState *g, int seat);
int targetable(const GameState *g, int seat, int target); /* 對 seat 來說，target 是能選的敵人（活著、沒隱身） */
int effective_ac(const GameState *g, int unit);            /* 盾牆加成之後 */
int attack_bonus(const GameState *g, int attacker, int target, AttackKind kind);
/* d20 要擲到幾以上才命中（2–20）：目標 AC − 攻擊加值；擲 1 一定沒中、擲 20 一定命中而且爆擊 */
int hit_need(const GameState *g, int attacker, int target, AttackKind kind);
int attack_mode(const GameState *g, int attacker, int target, AttackKind kind); /* +1 優勢、-1 劣勢 */
/* 傷害的最終值：加上號令，再套用目標的減免（王國聖甲） */
int final_damage(const GameState *g, int attacker, int target, int rolled);
/* 技能影響的格子：mark[y][x] = 1；回傳格數 */
int skill_tiles(const GameState *g, int unit, int slot, int x, int y, unsigned char mark[MAP_H][MAP_W]);
/* 技能範圍內會受影響的單位（照 affects 篩選）；回傳人數 */
int skill_targets(const GameState *g, int unit, int slot, int x, int y, int out[NUM_UNITS]);
/* 移動時的藉機攻擊：離開身邊的敵人（leaving）或走進守備範圍（entering）；回傳人數 */
int reactions_leaving(const GameState *g, int unit, int x, int y, int out[NUM_UNITS]);
int reactions_entering(const GameState *g, int unit, int fx, int fy, int out[NUM_UNITS]);
/* 推：從 (fx,fy) 往 unit 的方向推 steps 格；回傳停下來的位置，撞到東西時 *hit 設成撞到的單位（牆是 -2），掉河 *drown = 1 */
void push_result(const GameState *g, int unit, int fx, int fy, int steps, int *ox, int *oy, int *hit, int *drown);
void round_scores(const GameState *g, int score[NUM_SEATS]);
int kill_points(const GameState *g, int seat); /* 對方陣亡隊員的 KILL_VALUE 總和 */
int total_score(const GameState *g, int seat); /* g->score + 擊殺分 */

/* ---- 驗證：seat 是送指令的那一方 ---- */
ErrCode validate_activate(const GameState *g, int seat, int unit);
ErrCode validate_move(const GameState *g, int seat, int unit, int x, int y);
ErrCode validate_shoot(const GameState *g, int seat, int unit, int target);
ErrCode validate_melee(const GameState *g, int seat, int unit, int target);
ErrCode validate_skill(const GameState *g, int seat, int unit, int slot, int x, int y);
ErrCode validate_end(const GameState *g, int seat, int unit);

/* 套用事件。不做驗證：事件一定是 server 驗證過才送出的。 */
void apply_event(GameState *g, const Event *ev);

#endif
