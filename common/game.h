/* game.h — 共用規則模組（client 與 server 都編譯進去）
 *
 * 規則只寫一份：
 *   - validate_*：這個動作合不合法（client 送出前擋、server 收到後再驗）
 *   - apply_event：事件套用後的狀態（兩邊用同一份程式碼，結果才會一致）
 *   - 其他查詢：移動花費、命中門檻、優勢劣勢、據點歸屬……都只看狀態、沒有隨機性
 * 擲骰不在這裡，只在 server（server/match.c）。
 *
 * 四個不對稱陣營，各有專屬兵種與人數（完整設計見 docs/factions.md）：
 *   王國遊騎隊（4）、矮人鐵衛（5）、綠皮戰幫（8）、腐沼教團（6）
 * 通用規則摘要：
 *   - 每次啟動 2 點行動點；移動、射擊、近戰、技能各花 1 點（衝鋒花 2 點）
 *   - 一次啟動中射擊、近戰各最多一次（矮人「連擊」各兩次）
 *   - 攻擊擲 d20 ≥ 門檻就命中；目標在森林／山地，射擊方劣勢；目標被標記，攻擊方優勢
 *   - 反擊：自己的隊員都動完、對方還有隊員沒動時，可以讓一名已行動的隊員做 1 個動作
 *   - 每回合結束時佔領據點的一方，每個據點得 1 分；擊倒敵人得到它的擊殺分；4 回合後比總分；全滅提前結束
 */
#ifndef GAME_H
#define GAME_H

#include <stdint.h>

#define MAP_W 13
#define MAP_H 9
#define NUM_SEATS 2
#define UNITS_PER_SEAT 8                       /* 每一席最多幾名；實際人數看陣營 */
#define NUM_UNITS (NUM_SEATS * UNITS_PER_SEAT) /* 席位 0 → 0–7，席位 1 → 8–15 */
#define MAX_OBJECTIVES 4
#define MAX_ROUNDS 6 /* 打滿還沒分出勝負就比擊殺分 */
#define AP_PER_ACTIVATION 2
#define FATE_SIDES 6 /* 命運骰：每次攻擊擲一顆 d6 決定結果 */
#define KNOCK_DAMAGE 2 /* 被擊退撞到東西時受的傷害 */
#define FUMBLE_SLIP_DAMAGE 3  /* 滑倒自己受的傷害（接著往隨機方向滑一格） */
#define FUMBLE_THROW_DAMAGE 4 /* 武器脫手砸到人的傷害 */
#define CHARGE_EXTRA_MOVE 2
#define TURN_SECONDS 45 /* 每次啟動（含選人）的時間限制，server 可以用 -T 改 */
#define COUNTER_MOVE 1 /* 反擊時最多移動多少（第二版規則拿掉了反擊，留著給舊快照用不到） */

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
    U_DW_BERSERKER,
    /* 綠皮戰幫 */
    U_GS_WARBOSS,
    U_GS_GOBLIN,
    U_GS_AXE,
    U_GS_SPEAR,
    U_GS_TROLL,
    U_GS_SHAMAN,
    /* 腐沼教團 */
    U_PL_PRIEST,
    U_PL_HULK,
    U_PL_BANNER,
    U_PL_ARCHER,
    U_PL_LEECH,
    U_PL_ASSASSIN,
    UNIT_TYPE_COUNT,
} UnitType;

/* 主動技能（花行動點） */
typedef enum {
    SK_NONE = 0,
    SK_CHARGE,  /* 劍士：衝鋒（另有專用指令 CHARGE） */
    SK_AIM,     /* 長弓手：瞄準（AIM） */
    SK_HEAL,    /* 牧師：治療（HEAL），也會解除感染 */
    SK_MARK,    /* 遊俠：標記（MARK） */
    SK_COMMAND, /* 鐵衛隊長：號令，相鄰隊友本回合下次攻擊門檻 −2、傷害 +2 */
    SK_WARCRY,  /* 戰酋：戰嚎，2 格內隊友本回合移動 +1（每回合一次） */
    SK_EXPLODE, /* 自爆哥布林：引爆，周圍 1 格（含斜角）所有單位受傷，自己陣亡 */
    SK_FRENZY,  /* 薩滿：狂熱，2 格內隊友（含自己）本回合下次攻擊傷害 +2（每回合一次） */
    SK_SPREAD,  /* 疫病祭司：散播，2 格內敵人感染（每回合一次） */
    SK_DRAIN,   /* 屍蛆術士：汲取，射程內感染的敵人受傷，自己或相鄰隊友回等量的血 */
} Skill;

/* 被動能力 */
enum {
    PA_SHIELDWALL = 1 << 0, /* 盾衛：相鄰隊友被射擊時，射擊方劣勢 */
    PA_VOLLEY = 1 << 1,     /* 火銃手：同一次啟動的第二發射擊門檻 −2 */
    PA_CLEAVE = 1 << 2,     /* 斧狂戰士：近戰命中時，目標相鄰的另一名敵人受 1 點傷害 */
    PA_PIERCE = 1 << 3,     /* 投矛手：射擊無視掩體 */
    PA_REGEN = 1 << 4,      /* 洞穴巨魔：每次啟動開始時回 2 血 */
    PA_PUSSKIN = 1 << 5,    /* 腐屍巨漢：近戰攻擊它的敵人會被感染 */
    PA_STENCH = 1 << 6,     /* 瘟疫旗手：2 格內的敵人命中門檻 +2 */
    PA_EXECUTE = 1 << 7,    /* 骨刃刺客：對感染的目標傷害 +2 */
};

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
    int range;      /* 0 表示不能射擊 */
    int shoot_need; /* 射擊門檻 = shoot_need + 距離 / 2 */
    Dice shoot_dmg;
    int melee_need; /* 0 表示不能近戰 */
    Dice melee_dmg;
    Skill skill;
    int passive; /* PA_* */
    int ctrl;    /* 控制值：據點由附近控制值總和較高的一方佔領（精英 2、雜兵 1、哥布林 0） */
} UnitStats;

typedef struct {
    const char *name;  /* 協定裡用的名字 */
    const char *label; /* 中文名稱 */
    int count;
    UnitType roster[UNITS_PER_SEAT]; /* 固定陣容 */
} FactionInfo;

extern const UnitStats UNIT_STATS[UNIT_TYPE_COUNT];
extern const char *const UNIT_DESC[UNIT_TYPE_COUNT];   /* 兵種能力的說明（畫面用） */
extern const char *const FACTION_DESC[FACTION_COUNT];  /* 陣營特性的說明（畫面用） */
extern const FactionInfo FACTIONS[FACTION_COUNT];
extern const Dice HEAL_DICE;    /* 牧師治療 */
extern const Dice EXPLODE_DICE; /* 自爆哥布林 */
extern const Dice DRAIN_DICE;   /* 屍蛆術士 */
extern const int TILE_MOVE_COST[TILE_TYPE_COUNT]; /* 0 表示不能走 */

typedef struct {
    int present; /* 這個位置有沒有隊員（人少的陣營後面幾格是空的） */
    int id;
    int owner_seat;
    UnitType type;
    int x, y;
    int hp;        /* ≤ 0 表示陣亡 */
    int done;      /* 本回合行動過了 */
    int marked;    /* 被遊俠標記，到回合結束 */
    int infected;  /* 感染：受到的攻擊傷害 +2，治療才會解除 */
    int countered; /* 本回合反擊過了 */
    int buff_need; /* 下次攻擊的門檻調整（號令 −2），用掉或回合結束就歸零 */
    int buff_dmg;  /* 下次攻擊的傷害加成（號令、狂熱 +2），用掉或回合結束就歸零 */
    int move_bonus; /* 本回合移動加成（戰嚎） */
    int skill_used; /* 本回合用過「每回合一次」的技能 */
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
    int ap;          /* 啟動中隊員剩下的行動點 */
    int counter;     /* 1：輪到的一方是「反擊」，只能選已行動的隊員做 1 個動作，或放棄 */
    int moved;       /* 啟動中隊員這次啟動移動過 */
    int aimed;       /* 啟動中的長弓手已經瞄準 */
    int shots, melees; /* 這次啟動已經射擊、近戰幾次 */
    int score[NUM_SEATS];
    GameMode mode;   /* 勝利條件 */
    int quota;       /* 這一輪輪到的一方還能連續啟動幾名（人多的一方一輪動多人，雙方差不多同時動完） */
    int followup;    /* 剛套用的攻擊後面還有一則事件要來（大失誤 → EV_FUMBLE、爆擊 → EV_KNOCK）；server 一定會接著送，不進快照 */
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
    EV_SKILL,  /* 其他陣營的主動技能，依 unit 的兵種決定效果 */
    EV_END_ACT,
    EV_PASS,    /* 放棄這次反擊 */
    EV_TIMEOUT, /* 回合逾時：unit 的行動直接結束（還沒啟動的也算行動過） */
    EV_FUMBLE,  /* 命運骰 1：糗事。unit 出糗，kind 見 FumbleKind（存在 aux），target 是被波及的人，amount 是傷害 */
    EV_KNOCK,   /* 命運骰 6：unit 被擊退到 (x,y)；aux 見 KnockResult，target 是撞到的人，amount 是撞擊傷害 */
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
    OVER_COMMANDER, /* 斬首模式：指揮官陣亡 */
} OverReason;

/* 命運骰擲出 1 時的糗事 */
typedef enum {
    FUMBLE_SLIP = 0, /* 滑倒：自己受傷、往隨機方向滑一格，這次行動直接結束 */
    FUMBLE_ALLY,     /* 打到旁邊的隊友：1.5 倍傷害，再把他打飛一格 */
    FUMBLE_THROW,    /* 武器脫手：砸到 2 格內隨機一人，自己去撿武器，行動結束 */
} FumbleKind;

/* 擊退的結果 */
typedef enum {
    KNOCK_MOVED = 0, /* 一路沒擋，退到 (x,y) */
    KNOCK_WALL,      /* 撞到山或地圖邊緣：停在 (x,y)，受傷 */
    KNOCK_UNIT,      /* 撞到別人：停在 (x,y)，兩個都受傷 */
    KNOCK_DROWN,     /* 掉進 (x,y) 的河裡，直接淘汰 */
} KnockResult;

typedef struct {
    EventType type;
    uint32_t seq;
    int unit;                  /* 做動作的隊員 */
    int x, y;                  /* MOVE / CHARGE 的目的地 */
    int target;                /* ATTACK / CHARGE / HEAL / MARK / SKILL 的對象（SKILL 沒有對象時 -1） */
    AttackKind kind;           /* ATTACK（CHARGE 一定是近戰） */
    int roll, roll2;           /* 命運骰 d6；roll2 是優勢或劣勢時的第二顆，沒有就是 0 */
    int reroll;                /* 綠皮怒氣（第一擊沒中）重擲的那一顆，沒有就是 0 */
    int need, hit, dmg;        /* need：加上修正後的命運值（1–6）；hit：不是大失誤；dmg：傷害（已含所有加成與減免） */
    int splash;                /* 斧狂戰士波及的另一名敵人，沒有就是 -1 */
    int amount;                /* HEAL / SKILL：回復量或技能的數值 */
    int aux;                   /* SKILL：汲取時回血的隊員 */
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
int faction_from_name(const char *name); /* 找不到回傳 -1 */
const char *mode_name(GameMode m);  /* 協定用的名字 DECAP / WIPE */
const char *mode_label(GameMode m); /* 中文：斬首 / 殲滅 */
int mode_from_name(const char *name); /* 找不到回傳 -1 */
const char *unit_glyph(UnitType t); /* 兵種名稱的第一個字，畫面上當代號用，例如「劍」 */
const char *skill_name(Skill s);    /* 技能的中文名稱；沒有技能回傳 NULL */

/* 地圖檔格式見 maps/map01.txt 開頭的說明 */
int map_load(Map *m, int id, const char *path);

/* 開局狀態：雙方照陣營的固定陣容放在出生點 */
void game_init(GameState *g, const Map *m, Faction f0, Faction f1);
int is_commander(UnitType t); /* 各陣營的指揮官：劍士、鐵衛隊長、戰酋、疫病祭司 */
int commander_of(const GameState *g, int seat); /* 該席指揮官的編號 */
/* 命運骰的修正（−2..+2）：兵種擅不擅長這種攻擊、遠距離射擊、號令、齊射、腐臭 */
int fate_bonus(const GameState *g, int attacker, int target, AttackKind kind);
/* 命運值決定傷害倍率：2–3 原傷害、4–5 重擊 ×1.25、6 爆擊 ×1.5（都無條件進位；1 是大失誤，沒有傷害）
 * 命運值 5 擊飛 1 格、6 擊飛 2 格 */
int fate_damage(int fate, int rolled);
const char *fate_name(int fate);

/* ---- 查詢（純函式） ---- */
int seat_of_unit(int unit_id);
int unit_alive(const Unit *u); /* 有這個隊員而且還活著 */
const UnitStats *stats_of(const Unit *u);
int distance(int x1, int y1, int x2, int y2);
int in_bounds(int x, int y);
int unit_at(const GameState *g, int x, int y); /* 活著的單位編號，沒有就 -1 */
int tile_free(const GameState *g, int x, int y);
int tile_is_cover(const GameState *g, int x, int y);
int move_budget(const GameState *g, int unit); /* 這次移動最多花多少 */
int move_cost(const GameState *g, int unit, int x, int y); /* 走不到回傳 -1 */
int attack_limit(const GameState *g, int unit); /* 一次啟動射擊、近戰各幾次 */
int can_activate_any(const GameState *g, int seat);
int can_counter_any(const GameState *g, int seat);
int game_round_over(const GameState *g);
int seat_wiped_out(const GameState *g, int seat);
int timeout_unit(const GameState *g); /* 逾時要結束誰；反擊中沒選人時回傳 -1（改送 PASS） */
int objective_owner(const GameState *g, int i);
#define OBJ_RANGE 1 /* 據點周圍幾格內的隊員算數 */
int objective_in_zone(const GameState *g, int i, int x, int y); /* (x,y) 在第 i 個據點的範圍內 */
void objective_control(const GameState *g, int i, int ctrl[NUM_SEATS]); /* 範圍內雙方的控制值總和 */
int attack_mode(const GameState *g, int attacker, int target, AttackKind kind); /* +1 優勢、-1 劣勢 */
void round_scores(const GameState *g, int score[NUM_SEATS]);
/* 擊殺分：對方陣亡隊員的 KILL_VALUE 總和，不管是怎麼死的（攻擊、引爆波及、感染）。
 * 從單位狀態直接算，不另外存，所以 server、client、快照都不用多傳東西 */
int kill_points(const GameState *g, int seat);
extern const int KILL_VALUE[UNIT_TYPE_COUNT];
#define HEAL_RANGE 3 /* 牧師治療的距離 */
/* 總分 = 據點分（g->score）+ 擊殺分 */
int total_score(const GameState *g, int seat);
/* 傷害的最終值：加上各種加成後，再套用目標的減免（腐皮） */
int final_damage(const GameState *g, int attacker, int target, AttackKind kind, int rolled);
/* 斧狂戰士命中後波及誰（目標相鄰的另一名敵人，編號最小的）；沒有回傳 -1 */
int cleave_target(const GameState *g, int attacker, int target);
/* 汲取時回血給誰（自己或相鄰隊友裡缺血最多的） */
int drain_heal_target(const GameState *g, int unit);

/* ---- 驗證：seat 是送指令的那一方 ---- */
ErrCode validate_activate(const GameState *g, int seat, int unit);
ErrCode validate_move(const GameState *g, int seat, int unit, int x, int y);
ErrCode validate_shoot(const GameState *g, int seat, int unit, int target);
ErrCode validate_melee(const GameState *g, int seat, int unit, int target);
ErrCode validate_charge(const GameState *g, int seat, int unit, int target, int x, int y);
ErrCode validate_aim(const GameState *g, int seat, int unit);
ErrCode validate_heal(const GameState *g, int seat, int unit, int target);
ErrCode validate_mark(const GameState *g, int seat, int unit, int target);
/* 其他陣營的技能；不需要對象的技能 target 給 -1 */
ErrCode validate_skill(const GameState *g, int seat, int unit, int target);
ErrCode validate_end(const GameState *g, int seat, int unit);
ErrCode validate_pass(const GameState *g, int seat);

/* 套用事件。不做驗證：事件一定是 server 驗證過才送出的。 */
void apply_event(GameState *g, const Event *ev);

#endif
