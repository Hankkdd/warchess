#include "session.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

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
    static const char *n[] = {"連線中", "大廳", "房間", "對局中", "對局結束", "已斷線"};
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
}

void session_closed(Session *s)
{
    if (s->phase == PH_CLOSED)
        return;
    s->phase = PH_CLOSED;
    s->pending = 0;
    set_status(s, "和 server 的連線中斷了");
}

/* ---- 收到 server 的訊息 ---- */

static const char *unit_label(const GameState *g, int id)
{
    static char buf[4][32];
    static int k = 0;
    k = (k + 1) % 4;
    const Unit *u = &g->units[id];
    snprintf(buf[k], sizeof(buf[k]), "%s%d", u->type == UNIT_SNIPER ? "狙" : "突", id);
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
    case EV_SHOT:
        add_log(s, "%s 射擊 %s：擲 %d／需要 %d，%s", unit_label(g, e->unit), unit_label(g, e->target),
                e->roll, e->need, e->hit ? "命中" : "沒中");
        if (e->hit && g->units[e->target].hp <= 0)
            add_log(s, "%s 陣亡", unit_label(g, e->target));
        break;
    case EV_END_ACT:
        add_log(s, "%s 結束行動", unit_label(g, e->unit));
        break;
    case EV_ROUND:
        add_log(s, "第 %d 回合結束，比分 %d : %d", e->round, e->score0, e->score1);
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

    apply_event(&s->g, e);
    s->last_shot_target = e->type == EV_SHOT ? e->target : -1;
    describe_event(s, e);
    s->pending = 0;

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
        s->phase = PH_LOBBY;
        set_status(s, "歡迎 %s：開一間房，或輸入房號加入", s->name);
        break;
    case SM_ROOM_JOINED:
        s->room_id = m.room_id;
        s->seat = m.seat;
        s->phase = PH_ROOM;
        s->ready_sent = 0;
        s->opponent[0] = '\0';
        set_status(s, "進入房間 %d（席位 %d），等對手", m.room_id, m.seat);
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
        if (s->phase == PH_ROOM) {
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
        s->pending = 0;
        set_status(s, "server 拒絕：%s（%s）", err_text(m.err), err_name(m.err));
        /* 正常的 client 在本地就擋掉了，對局中收到 ERR 代表兩邊不同步 */
        if (s->phase == PH_PLAYING && m.err != E_PARSE)
            session_sync(s);
        break;
    case SM_PONG:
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
    return s->phase == PH_PLAYING && !s->pending && !s->awaiting_sync && !s->g.over &&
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

ErrCode session_end(Session *s)
{
    int u = s->g.active_unit;
    return submit(s, validate_end(&s->g, s->seat, u), (Cmd){.type = CMD_END_ACTIVATION, .unit = u});
}
