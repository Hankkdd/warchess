#include "session.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static long long clock_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void set_status(Session *s, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s->status, sizeof(s->status), fmt, ap);
    va_end(ap);
    s->changed = 1;
}

static void add_log(Session *s, const char *fmt, ...)
{
    memmove(s->log[1], s->log[0], sizeof(s->log[0]) * (SESSION_LOG_LINES - 1));
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s->log[0], sizeof(s->log[0]), fmt, ap);
    va_end(ap);
    if (s->log_n < SESSION_LOG_LINES)
        s->log_n++;
    s->changed = 1;
}

static void send_cmd(Session *s, Cmd c)
{
    if (s->send)
        s->send(s->send_ctx, &c);
}

const char *session_phase_name(Phase p)
{
    static const char *n[] = {"連線中", "大廳", "房間", "對局中", "對局結束", "重新連線中", "已斷線"};
    return (unsigned)p < sizeof(n) / sizeof(n[0]) ? n[p] : "?";
}

static const char *err_text(ErrCode e)
{
    switch (e) {
    case OK:              return "可以";
    case E_NOT_YOUR_TURN: return "還沒輪到你";
    case E_NO_AP:         return "行動點用完了";
    case E_OUT_OF_RANGE:  return "超出範圍";
    case E_BLOCKED:       return "那一格不能走";
    case E_BAD_TARGET:    return "不能選這個目標";
    case E_ALREADY_DONE:  return "這名隊員本回合已經行動過";
    case E_BAD_STATE:     return "現在不能這樣做";
    case E_NO_SUCH_ROOM:  return "沒有這間房";
    case E_ROOM_FULL:     return "房間滿了";
    case E_PARSE:         return "格式錯誤";
    }
    return "未知錯誤";
}

void session_init(Session *s, const Map *map, const char *name, SendFn send, void *ctx)
{
    memset(s, 0, sizeof(*s));
    s->map = *map;
    snprintf(s->name, sizeof(s->name), "%s", name);
    s->seat = -1;
    s->room_id = -1;
    s->last_shot_target = -1;
    s->send = send;
    s->send_ctx = ctx;
    s->changed = 1;
}

void session_start(Session *s, long now)
{
    Cmd c = {.type = CMD_HELLO};
    snprintf(c.name, sizeof(c.name), "%s", s->name);
    send_cmd(s, c);
    s->last_ping = now;
    set_status(s, "已連線，登記暱稱 %s", s->name);
}

void session_tick(Session *s, long now)
{
    if (s->phase == PH_CLOSED)
        return;
    if (now - s->last_ping >= PING_INTERVAL) {
        send_cmd(s, (Cmd){.type = CMD_PING});
        s->last_ping = now;
    }
    /* 在大廳時每 2 秒更新一次房間列表 */
    if (s->phase == PH_LOBBY && now - s->last_list >= 2) {
        send_cmd(s, (Cmd){.type = CMD_LIST_ROOMS});
        s->last_list = now;
    }
}

int session_closed(Session *s)
{
    if (s->phase == PH_CLOSED)
        return 0;
    s->pending = 0;
    s->awaiting_sync = 0;
    if ((s->phase == PH_PLAYING || s->phase == PH_RECONNECTING) && s->token[0]) {
        if (s->phase != PH_RECONNECTING)
            add_log(s, "和 server 的連線中斷了");
        s->phase = PH_RECONNECTING;
        set_status(s, "連線中斷，重新連線中…");
        return 1;
    }
    s->phase = PH_CLOSED;
    set_status(s, "和 server 的連線中斷了");
    return 0;
}

void session_reconnect_start(Session *s, long now)
{
    Cmd c = {.type = CMD_RECONNECT, .player_id = s->player_id};
    snprintf(c.token, sizeof(c.token), "%s", s->token);
    send_cmd(s, c);
    s->rejoining = 1;
    s->retry_reconnect = 0;
    s->last_ping = now;
    set_status(s, "已重新連上 server，回到對局中…");
}

void session_give_up(Session *s)
{
    s->phase = PH_CLOSED;
    s->rejoining = 0;
    set_status(s, "重新連線失敗，對局已經結束");
    add_log(s, "重新連線失敗");
}

int session_time_left(const Session *s)
{
    if (s->turn_limit <= 0 || s->phase != PH_PLAYING || s->g.over)
        return -1;
    long long left = (s->turn_deadline_ms - clock_ms() + 999) / 1000;
    return left < 0 ? 0 : (int)left;
}

/* ---- 收到 server 的訊息 ---- */

static const char *unit_label(const GameState *g, int id)
{
    static char buf[4][32];
    static int k = 0;
    k = (k + 1) % 4;
    const Unit *u = &g->units[id];
    snprintf(buf[k], sizeof(buf[k]), "%s%d", unit_glyph(u->type), id);
    return buf[k];
}

static const char *over_text(const Session *s, const Event *e)
{
    int i_won = e->winner_seat == s->seat;
    switch (e->reason) {
    case OVER_WIPEOUT:    return i_won ? "敵方全滅" : "我方全滅";
    case OVER_ROUNDS:     return "打滿回合比分數";
    case OVER_SURRENDER:  return i_won ? "對手投降" : "你投降了";
    case OVER_DISCONNECT: return i_won ? "對手斷線" : "連線中斷";
    case OVER_COMMANDER:  return i_won ? "斬殺敵方指揮官" : "我方指揮官陣亡";
    }
    return "";
}

static void describe_event(Session *s, const Event *e)
{
    const GameState *g = &s->g;
    switch (e->type) {
    case EV_ACTIVATE:
        add_log(s, "%s 開始行動", unit_label(g, e->unit));
        break;
    case EV_MOVE:
        add_log(s, "%s 移動到 (%d,%d)", unit_label(g, e->unit), e->x, e->y);
        break;
    case EV_ATTACK:
    case EV_CHARGE: {
        char dice[96];
        /* 優勢或劣勢只看目標有沒有被標記、站在哪裡，套用攻擊後都沒變，可以直接算 */
        int mode = attack_mode(g, e->unit, e->target, e->kind);
        if (e->roll2)
            snprintf(dice, sizeof(dice), "命運骰 %d、%d（%s）", e->roll, e->roll2, mode > 0 ? "優勢取高" : "劣勢取低");
        else
            snprintf(dice, sizeof(dice), "命運骰 %d", e->roll);
        if (e->reroll) { /* 綠皮怒氣：第一擊大失誤重擲 */
            size_t l = strlen(dice);
            snprintf(dice + l, sizeof(dice) - l, "，怒氣重擲 %d", e->reroll);
        }
        const char *verb = e->type == EV_CHARGE ? "衝鋒" : e->kind == ATK_MELEE ? "近戰" : "射擊";
        if (e->hit)
            add_log(s, "%s %s %s：%s→%s，%d 傷害", unit_label(g, e->unit), verb, unit_label(g, e->target), dice,
                    fate_name(e->need), e->dmg);
        else
            add_log(s, "%s %s %s：%s→大失誤！", unit_label(g, e->unit), verb, unit_label(g, e->target), dice);
        if (e->hit && g->units[e->target].hp <= 0)
            add_log(s, "%s 陣亡", unit_label(g, e->target));
        break;
    }
    case EV_FUMBLE:
        if (e->aux == FUMBLE_SLIP)
            add_log(s, "%s 滑倒了！受 %d 傷害，這次行動結束", unit_label(g, e->unit), e->amount);
        else if (e->aux == FUMBLE_ALLY)
            add_log(s, "%s 打到隊友 %s！%d 傷害", unit_label(g, e->unit), unit_label(g, e->target), e->amount);
        else
            add_log(s, "%s 的武器脫手飛出去，砸中 %s！%d 傷害", unit_label(g, e->unit), unit_label(g, e->target),
                    e->amount);
        break;
    case EV_KNOCK:
        if (e->aux == KNOCK_DROWN)
            add_log(s, "%s 被擊飛掉進河裡，淘汰！", unit_label(g, e->unit));
        else if (e->aux == KNOCK_UNIT)
            add_log(s, "%s 被擊飛撞上 %s，兩人各受 %d 傷害", unit_label(g, e->unit), unit_label(g, e->target), e->amount);
        else if (e->aux == KNOCK_WALL)
            add_log(s, "%s 被擊飛撞牆，受 %d 傷害", unit_label(g, e->unit), e->amount);
        else
            add_log(s, "%s 被擊飛到 (%d,%d)", unit_label(g, e->unit), e->x, e->y);
        break;
    case EV_HEAL:
        add_log(s, "%s 治療 %s，回復 %d", unit_label(g, e->unit), unit_label(g, e->target), e->amount);
        break;
    case EV_AIM:
        add_log(s, "%s 瞄準中（下一發傷害加倍）", unit_label(g, e->unit));
        break;
    case EV_MARK:
        add_log(s, "%s 標記了 %s（全隊攻擊它時取得優勢）", unit_label(g, e->unit), unit_label(g, e->target));
        break;
    case EV_SKILL: {
        const char *who = unit_label(g, e->unit);
        switch (stats_of(&g->units[e->unit])->skill) {
        case SK_COMMAND: add_log(s, "%s 號令 %s（下次攻擊門檻 −2、傷害 +2）", who, unit_label(g, e->target)); break;
        case SK_WARCRY:  add_log(s, "%s 戰嚎（附近隊友本回合移動 +1）", who); break;
        case SK_EXPLODE: add_log(s, "%s 引爆！周圍單位各受 %d 傷害", who, e->amount); break;
        case SK_FRENZY:  add_log(s, "%s 狂熱（附近隊友下次攻擊傷害 +2）", who); break;
        case SK_SPREAD:  add_log(s, "%s 散播瘟疫（附近敵人感染）", who); break;
        case SK_DRAIN:
            add_log(s, "%s 汲取 %s %d 點，%s 回復", who, unit_label(g, e->target), e->amount, unit_label(g, e->aux));
            break;
        default: break;
        }
        break;
    }
    case EV_PASS:
        add_log(s, "放棄反擊");
        break;
    case EV_END_ACT:
        add_log(s, "%s 結束行動", unit_label(g, e->unit));
        break;
    case EV_TIMEOUT:
        add_log(s, "時間到：%s 的行動自動結束", unit_label(g, e->unit));
        break;
    case EV_ROUND:
        add_log(s, "第 %d 回合結束，比分 %d : %d（含擊殺分）", e->round, e->score0 + kill_points(g, 0), e->score1 + kill_points(g, 1));
        break;
    case EV_GAME_OVER:
        if (e->winner_seat < 0)
            add_log(s, "對局結束：平手（%s）", over_text(s, e));
        else
            add_log(s, "對局結束：%s（%s）", e->winner_seat == s->seat ? "你贏了" : "你輸了", over_text(s, e));
        break;
    }
}

static void on_event(Session *s, const Event *e)
{
    if (s->phase != PH_PLAYING && s->phase != PH_OVER)
        return;
    if (s->awaiting_sync || e->seq <= s->g.last_seq)
        return; /* 等快照中，或是快照已經包含的舊事件 */
    if (e->seq != s->g.last_seq + 1) {
        /* 跳號：漏收了，跟 server 要一份完整快照 */
        set_status(s, "事件跳號（%u → %u），重新同步", s->g.last_seq, e->seq);
        session_sync(s);
        return;
    }

    int prev_score[NUM_SEATS] = {s->g.score[0], s->g.score[1]};
    int prev_kill[NUM_SEATS] = {kill_points(&s->g, 0), kill_points(&s->g, 1)};
    int alive_before[NUM_UNITS];
    for (int i = 0; i < NUM_UNITS; i++)
        alive_before[i] = unit_alive(&s->g.units[i]);
    int has_unit = e->unit >= 0 && e->unit < NUM_UNITS;
    int ox = has_unit ? s->g.units[e->unit].x : -1, oy = has_unit ? s->g.units[e->unit].y : -1;
    int skill = has_unit && s->g.units[e->unit].present ? stats_of(&s->g.units[e->unit])->skill : SK_NONE;
    apply_event(&s->g, e);
    {
        unsigned k = s->fxq_n++ % SESSION_FXQ;
        s->fxq[k].ev = *e;
        s->fxq[k].skill = skill;
        s->fxq[k].ox = ox;
        s->fxq[k].oy = oy;
        s->fxq[k].died = 0;
        for (int i = 0; i < NUM_UNITS; i++)
            if (alive_before[i] && !unit_alive(&s->g.units[i]))
                s->fxq[k].died |= 1u << i;
    }
    for (int k = 0; k < NUM_SEATS; k++) {
        int d = kill_points(&s->g, k) - prev_kill[k];
        if (d > 0)
            add_log(s, "%s 擊殺 +%d 分", k == s->seat ? "你" : "對手", d);
    }
    if (e->type == EV_ROUND) {
        s->round_serial++;
        s->round_done = e->round;
        for (int k = 0; k < NUM_SEATS; k++)
            s->round_gain[k] = s->g.score[k] - prev_score[k];
    }
    s->last_shot_target = (e->type == EV_ATTACK || e->type == EV_CHARGE) ? e->target : -1;
    if (e->type == EV_ATTACK || e->type == EV_CHARGE) {
        s->fx_serial++;
        s->fx_from = e->unit;
        s->fx_to = e->target;
        s->fx_hit = e->hit;
        s->fx_melee = e->type == EV_CHARGE || e->kind == ATK_MELEE;
        s->fx_charge = e->type == EV_CHARGE;
        s->fx_roll = e->roll;
        s->fx_roll2 = e->roll2;
        s->fx_need = e->need;
        s->fx_dmg = e->dmg;
        s->fx_mode = attack_mode(&s->g, e->unit, e->target, e->kind); /* 套用後算也一樣：位置與標記都沒變 */
    }
    if (e->type == EV_HEAL) {
        s->heal_serial++;
        s->heal_target = e->target;
        s->heal_amount = e->amount;
    }
    describe_event(s, e);
    s->pending = 0;
    if (s->g.active_unit == -1 && s->turn_limit > 0)
        s->turn_deadline_ms = clock_ms() + s->turn_limit * 1000LL; /* 一次啟動結束，server 也在這時重設計時 */

    if (e->type == EV_GAME_OVER) {
        s->phase = PH_OVER;
        set_status(s, "%s", s->log[0]);
    } else if (session_my_turn(s)) {
        set_status(s, s->g.active_unit == -1 ? "輪到你：選一名隊員" : "輪到你：移動、射擊或結束");
    } else {
        set_status(s, "等對手行動");
    }
}

void session_handle_line(Session *s, const char *line)
{
    SrvMsg m;
    if (parse_srv(line, &m) != OK) {
        set_status(s, "看不懂 server 的訊息：%.60s", line);
        return;
    }

    switch (m.type) {
    case SM_WELCOME:
        s->player_id = m.player_id;
        snprintf(s->token, sizeof(s->token), "%s", m.token);
        if (!s->rejoining) {
            s->phase = PH_LOBBY;
            set_status(s, "歡迎 %s：開一間房，或輸入房號加入", s->name);
        }
        break;
    case SM_ROOM_JOINED:
        s->room_id = m.room_id;
        s->seat = m.seat;
        s->opponent[0] = '\0';
        if (s->rejoining)
            break; /* 重連：接著會收到快照 */
        s->phase = PH_ROOM;
        s->ready_sent = 0;
        set_status(s, "進入房間 %d（席位 %d），等對手", m.room_id, m.seat);
        break;
    case SM_PLAYER_DISCONNECTED:
        add_log(s, "%s 斷線了，等他重連（%d 秒）", m.name, m.seconds);
        set_status(s, "對手斷線，席位保留 %d 秒", m.seconds);
        break;
    case SM_PLAYER_BACK:
        add_log(s, "%s 重新連線回來了", m.name);
        set_status(s, session_my_turn(s) ? "對手回來了，輪到你" : "對手回來了，等對手行動");
        break;
    case SM_FACTION:
        if (m.seat >= 0 && m.seat < NUM_SEATS)
            s->faction[m.seat] = m.faction;
        break;
    case SM_MODE:
        s->mode = (GameMode)m.mode;
        break;
    case SM_TIMER:
        s->turn_limit = m.limit;
        s->turn_deadline_ms = clock_ms() + m.seconds * 1000LL;
        break;
    case SM_PLAYER_JOINED:
        snprintf(s->opponent, sizeof(s->opponent), "%s", m.name);
        set_status(s, "對手 %s 進房了，按準備開戰", m.name);
        break;
    case SM_PLAYER_LEFT:
        add_log(s, "%s %s", m.name, strcmp(m.reason, "disconnect") == 0 ? "斷線了" : "離開了");
        s->opponent[0] = '\0';
        if (s->phase == PH_ROOM) {
            s->ready_sent = 0;
            set_status(s, "對手離開了，等新的對手");
        }
        break;
    case SM_SNAPSHOT: {
        Map keep = s->map;
        s->g = m.snap;
        s->g.map = keep; /* 地圖不在網路上傳，用自己載入的 */
        s->awaiting_sync = 0;
        s->pending = 0;
        if (s->rejoining) {
            s->rejoining = 0;
            s->phase = PH_PLAYING;
            add_log(s, "重新連線成功，回到對局");
        } else if (s->phase == PH_ROOM) {
            s->phase = PH_PLAYING;
            s->log_n = 0;
            add_log(s, "開戰！你是席位 %d（%s）", s->seat, s->seat == 0 ? "左邊" : "右邊");
        }
        set_status(s, session_my_turn(s) ? "輪到你：選一名隊員" : "等對手行動");
        break;
    }
    case SM_EVENT:
        on_event(s, &m.ev);
        break;
    case SM_ERR:
        if (s->rejoining) {
            /* retry：舊連線還在，server 已經把它踢掉，稍後再試；其他：沒有這個對局了 */
            s->rejoining = 0;
            if (strcmp(m.message, "retry") == 0)
                s->retry_reconnect = 1;
            else
                session_give_up(s);
            break;
        }
        s->pending = 0;
        set_status(s, "server 拒絕：%s（%s）", err_text(m.err), err_name(m.err));
        /* 正常的 client 在本地就擋掉了，對局中收到 ERR 代表兩邊不同步 */
        if (s->phase == PH_PLAYING && m.err != E_PARSE)
            session_sync(s);
        break;
    case SM_PONG:
        break;
    case SM_ROOMS:
        s->room_n = m.room_n;
        memcpy(s->room_ids, m.room_ids, sizeof(s->room_ids));
        memcpy(s->room_host, m.room_host, sizeof(s->room_host));
        break;
    }
    s->changed = 1;
}

/* ---- 大廳與房間 ---- */

void session_create_room(Session *s)
{
    if (s->phase != PH_LOBBY) {
        set_status(s, "要在大廳才能開房");
        return;
    }
    send_cmd(s, (Cmd){.type = CMD_CREATE_ROOM});
}

void session_create_ai_room(Session *s)
{
    if (s->phase != PH_LOBBY) {
        set_status(s, "要在大廳才能開房");
        return;
    }
    send_cmd(s, (Cmd){.type = CMD_CREATE_AI_ROOM});
}

void session_join_room(Session *s, int room_id)
{
    if (s->phase != PH_LOBBY) {
        set_status(s, "要在大廳才能加入房間");
        return;
    }
    send_cmd(s, (Cmd){.type = CMD_JOIN_ROOM, .room_id = room_id});
}

void session_ready(Session *s)
{
    if (s->phase != PH_ROOM || s->ready_sent)
        return;
    send_cmd(s, (Cmd){.type = CMD_READY});
    s->ready_sent = 1;
    set_status(s, s->opponent[0] ? "已準備，等對手準備" : "已準備，等對手進房");
}

void session_leave(Session *s)
{
    if (s->phase != PH_ROOM && s->phase != PH_PLAYING && s->phase != PH_OVER)
        return;
    send_cmd(s, (Cmd){.type = CMD_LEAVE});
    s->phase = PH_LOBBY;
    s->room_id = -1;
    s->seat = -1;
    s->opponent[0] = '\0';
    s->pending = 0;
    set_status(s, "回到大廳");
}

void session_sync(Session *s)
{
    if (s->phase != PH_PLAYING && s->phase != PH_OVER)
        return;
    send_cmd(s, (Cmd){.type = CMD_SYNC});
    s->awaiting_sync = 1;
}

/* ---- 對局操作 ---- */

int session_my_turn(const Session *s)
{
    return s->phase == PH_PLAYING && !s->pending && !s->awaiting_sync && !s->g.over && !s->g.followup &&
           s->g.turn_seat == s->seat;
}

int session_can_act(const Session *s)
{
    return session_my_turn(s) && s->g.active_unit != -1;
}

/* 驗證失敗就提示原因；成功就送出並進入等待 */
static ErrCode submit(Session *s, ErrCode e, Cmd c)
{
    if (s->phase != PH_PLAYING || s->pending || s->awaiting_sync)
        e = s->phase == PH_PLAYING ? E_NOT_YOUR_TURN : E_BAD_STATE;
    if (e != OK) {
        set_status(s, "%s", err_text(e));
        return e;
    }
    send_cmd(s, c);
    s->pending = 1;
    s->changed = 1;
    return OK;
}

ErrCode session_activate(Session *s, int unit)
{
    return submit(s, validate_activate(&s->g, s->seat, unit),
                  (Cmd){.type = CMD_ACTIVATE, .unit = unit});
}

ErrCode session_move(Session *s, int x, int y)
{
    int u = s->g.active_unit;
    return submit(s, validate_move(&s->g, s->seat, u, x, y),
                  (Cmd){.type = CMD_MOVE, .unit = u, .x = x, .y = y});
}

ErrCode session_shoot(Session *s, int target)
{
    int u = s->g.active_unit;
    return submit(s, validate_shoot(&s->g, s->seat, u, target),
                  (Cmd){.type = CMD_SHOOT, .unit = u, .target = target});
}

ErrCode session_melee(Session *s, int target)
{
    int u = s->g.active_unit;
    return submit(s, validate_melee(&s->g, s->seat, u, target),
                  (Cmd){.type = CMD_MELEE, .unit = u, .target = target});
}

ErrCode session_charge(Session *s, int target, int x, int y)
{
    int u = s->g.active_unit;
    return submit(s, validate_charge(&s->g, s->seat, u, target, x, y),
                  (Cmd){.type = CMD_CHARGE, .unit = u, .target = target, .x = x, .y = y});
}

ErrCode session_aim(Session *s)
{
    int u = s->g.active_unit;
    return submit(s, validate_aim(&s->g, s->seat, u), (Cmd){.type = CMD_AIM, .unit = u});
}

ErrCode session_heal(Session *s, int target)
{
    int u = s->g.active_unit;
    return submit(s, validate_heal(&s->g, s->seat, u, target),
                  (Cmd){.type = CMD_HEAL, .unit = u, .target = target});
}

ErrCode session_mark(Session *s, int target)
{
    int u = s->g.active_unit;
    return submit(s, validate_mark(&s->g, s->seat, u, target),
                  (Cmd){.type = CMD_MARK, .unit = u, .target = target});
}

int session_charge_spot(const Session *s, int target, int *x, int *y)
{
    /* 目標旁邊、走得到、花費最少的格子 */
    static const int dx[] = {1, -1, 0, 0, 0}, dy[] = {0, 0, 1, -1, 0};
    const GameState *g = &s->g;
    int u = g->active_unit, best = -1;
    if (u < 0 || target < 0 || target >= NUM_UNITS)
        return 0;
    for (int k = 0; k < 4; k++) {
        int tx = g->units[target].x + dx[k], ty = g->units[target].y + dy[k];
        if (validate_charge(g, s->seat, u, target, tx, ty) != OK)
            continue;
        int c = (g->units[u].x == tx && g->units[u].y == ty) ? 0 : move_cost(g, u, tx, ty);
        if (best < 0 || c < best) {
            best = c;
            *x = tx;
            *y = ty;
        }
    }
    return best >= 0;
}

ErrCode session_skill(Session *s, int target)
{
    int u = s->g.active_unit;
    return submit(s, validate_skill(&s->g, s->seat, u, target),
                  (Cmd){.type = CMD_SKILL, .unit = u, .target = target});
}

ErrCode session_pass(Session *s)
{
    if (s->phase != PH_PLAYING || s->pending || s->awaiting_sync) {
        set_status(s, "現在不能放棄反擊");
        return E_BAD_STATE;
    }
    ErrCode e = validate_pass(&s->g, s->seat);
    if (e != OK) {
        set_status(s, "現在不是反擊的時機");
        return e;
    }
    send_cmd(s, (Cmd){.type = CMD_PASS});
    s->pending = 1;
    s->changed = 1;
    return OK;
}

void session_pick_faction(Session *s, Faction f)
{
    if (s->phase != PH_ROOM || s->ready_sent) {
        set_status(s, "要在房間裡、按準備之前選陣營");
        return;
    }
    send_cmd(s, (Cmd){.type = CMD_PICK_FACTION, .faction = f});
}

void session_pick_mode(Session *s, GameMode mode)
{
    if (s->phase != PH_ROOM || s->ready_sent) {
        set_status(s, "要在房間裡、按準備之前選模式");
        return;
    }
    send_cmd(s, (Cmd){.type = CMD_PICK_MODE, .mode = mode});
}

ErrCode session_end(Session *s)
{
    int u = s->g.active_unit;
    return submit(s, validate_end(&s->g, s->seat, u), (Cmd){.type = CMD_END_ACTIVATION, .unit = u});
}
