#include "protocol.h"

#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- 拆行 ---- */

void linebuf_init(LineBuf *lb)
{
    lb->len = 0;
}

int linebuf_push(LineBuf *lb, const char *data, size_t n)
{
    if (lb->len + n > sizeof(lb->buf))
        return -1;
    memcpy(lb->buf + lb->len, data, n);
    lb->len += n;
    return 0;
}

int linebuf_pop(LineBuf *lb, char *out, size_t outsz)
{
    char *nl = memchr(lb->buf, '\n', lb->len);
    if (!nl)
        return lb->len >= PROTO_MAX_LINE ? -1 : 0;

    size_t linelen = (size_t)(nl - lb->buf);
    if (linelen > 0 && lb->buf[linelen - 1] == '\r') /* nc 在某些環境會送 \r\n */
        linelen--;
    if (linelen >= PROTO_MAX_LINE || linelen >= outsz)
        return -1;

    memcpy(out, lb->buf, linelen);
    out[linelen] = '\0';

    size_t consumed = (size_t)(nl - lb->buf) + 1;
    memmove(lb->buf, lb->buf + consumed, lb->len - consumed);
    lb->len -= consumed;
    return 1;
}

int proto_split(char *line, char *argv[], int max)
{
    int argc = 0;
    char *save = NULL;
    for (char *tok = strtok_r(line, " \t", &save); tok && argc < max;
         tok = strtok_r(NULL, " \t", &save))
        argv[argc++] = tok;
    return argc;
}

/* ---- 小工具 ---- */

/* 整個字串都要是整數才算數 */
static int to_int(const char *s, int *out)
{
    char *end;
    errno = 0;
    long v = strtol(s, &end, 10);
    if (errno || end == s || *end != '\0' || v < -1000000 || v > 1000000)
        return 0;
    *out = (int)v;
    return 1;
}

int valid_token(const char *t)
{
    size_t n = strlen(t);
    if (n == 0 || n >= PROTO_TOKEN_LEN)
        return 0;
    for (size_t i = 0; i < n; i++)
        if (!isxdigit((unsigned char)t[i]))
            return 0;
    return 1;
}

int valid_name(const char *name)
{
    size_t n = strlen(name);
    if (n == 0 || n >= PROTO_MAX_NAME)
        return 0;
    for (size_t i = 0; i < n; i++)
        if (!isalnum((unsigned char)name[i]))
            return 0;
    return 1;
}

/* snprintf 包一層：截斷時回傳 -1 */
static int put(char *buf, size_t sz, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sz, fmt, ap);
    va_end(ap);
    return (n < 0 || (size_t)n >= sz) ? -1 : n;
}

/* 一行的 argv 暫存：parse 時先複製一份再切 */
typedef struct {
    char line[PROTO_MAX_LINE];
    char *argv[PROTO_MAX_ARGS + 1];
    int argc;
} Args;

static int split_copy(const char *line, Args *a)
{
    if (strlen(line) >= sizeof(a->line))
        return 0;
    strcpy(a->line, line);
    a->argc = proto_split(a->line, a->argv, PROTO_MAX_ARGS + 1);
    return a->argc > 0 && a->argc <= PROTO_MAX_ARGS;
}

/* 把 argv[from..] 依序轉成整數，個數必須剛好 n */
static int ints(const Args *a, int from, int n, int *out[])
{
    if (a->argc != from + n)
        return 0;
    for (int i = 0; i < n; i++)
        if (!to_int(a->argv[from + i], out[i]))
            return 0;
    return 1;
}

/* ---- Client → Server ---- */

static const char *CMD_NAMES[] = {
    [CMD_HELLO] = "HELLO",
    [CMD_RECONNECT] = "RECONNECT",
    [CMD_CREATE_ROOM] = "CREATE_ROOM",
    [CMD_CREATE_AI_ROOM] = "CREATE_AI_ROOM",
    [CMD_JOIN_ROOM] = "JOIN_ROOM",
    [CMD_READY] = "READY",
    [CMD_ACTIVATE] = "ACTIVATE",
    [CMD_MOVE] = "MOVE",
    [CMD_SHOOT] = "SHOOT",
    [CMD_MELEE] = "MELEE",
    [CMD_CHARGE] = "CHARGE",
    [CMD_AIM] = "AIM",
    [CMD_HEAL] = "HEAL",
    [CMD_MARK] = "MARK",
    [CMD_END_ACTIVATION] = "END_ACTIVATION",
    [CMD_SYNC] = "SYNC",
    [CMD_LEAVE] = "LEAVE",
    [CMD_PING] = "PING",
};
#define NUM_CMDS ((int)(sizeof(CMD_NAMES) / sizeof(CMD_NAMES[0])))

ErrCode parse_cmd(const char *line, Cmd *c)
{
    Args a;
    if (!split_copy(line, &a))
        return E_PARSE;

    memset(c, 0, sizeof(*c));
    int t = -1;
    for (int i = 0; i < NUM_CMDS; i++)
        if (strcmp(a.argv[0], CMD_NAMES[i]) == 0)
            t = i;
    if (t < 0)
        return E_PARSE;
    c->type = (CmdType)t;

    int ok;
    switch (c->type) {
    case CMD_HELLO:
        ok = a.argc == 2 && valid_name(a.argv[1]);
        if (ok)
            strcpy(c->name, a.argv[1]);
        break;
    case CMD_RECONNECT:
        ok = a.argc == 3 && to_int(a.argv[1], &c->player_id) && valid_token(a.argv[2]);
        if (ok)
            strcpy(c->token, a.argv[2]);
        break;
    case CMD_JOIN_ROOM:
        ok = ints(&a, 1, 1, (int *[]){&c->room_id});
        break;
    case CMD_ACTIVATE:
    case CMD_AIM:
    case CMD_END_ACTIVATION:
        ok = ints(&a, 1, 1, (int *[]){&c->unit});
        break;
    case CMD_MOVE:
        ok = ints(&a, 1, 3, (int *[]){&c->unit, &c->x, &c->y});
        break;
    case CMD_SHOOT:
    case CMD_MELEE:
    case CMD_HEAL:
    case CMD_MARK:
        ok = ints(&a, 1, 2, (int *[]){&c->unit, &c->target});
        break;
    case CMD_CHARGE:
        ok = ints(&a, 1, 4, (int *[]){&c->unit, &c->target, &c->x, &c->y});
        break;
    default: /* 沒有參數的指令 */
        ok = a.argc == 1;
        break;
    }
    return ok ? OK : E_PARSE;
}

int fmt_cmd(char *buf, size_t sz, const Cmd *c)
{
    const char *n = CMD_NAMES[c->type];
    switch (c->type) {
    case CMD_HELLO:          return put(buf, sz, "%s %s\n", n, c->name);
    case CMD_RECONNECT:      return put(buf, sz, "%s %d %s\n", n, c->player_id, c->token);
    case CMD_JOIN_ROOM:      return put(buf, sz, "%s %d\n", n, c->room_id);
    case CMD_ACTIVATE:
    case CMD_AIM:
    case CMD_END_ACTIVATION: return put(buf, sz, "%s %d\n", n, c->unit);
    case CMD_MOVE:           return put(buf, sz, "%s %d %d %d\n", n, c->unit, c->x, c->y);
    case CMD_SHOOT:
    case CMD_MELEE:
    case CMD_HEAL:
    case CMD_MARK:           return put(buf, sz, "%s %d %d\n", n, c->unit, c->target);
    case CMD_CHARGE:         return put(buf, sz, "%s %d %d %d %d\n", n, c->unit, c->target, c->x, c->y);
    default:                 return put(buf, sz, "%s\n", n);
    }
}

/* ---- Server → Client ---- */

int fmt_event(char *buf, size_t sz, const Event *e)
{
    unsigned s = e->seq;
    switch (e->type) {
    case EV_ACTIVATE: return put(buf, sz, "EV_ACTIVATE %u %d\n", s, e->unit);
    case EV_MOVE:     return put(buf, sz, "EV_MOVE %u %d %d %d\n", s, e->unit, e->x, e->y);
    case EV_ATTACK:
        return put(buf, sz, "EV_ATTACK %u %d %d %s %d %d %d %d %d\n", s, e->unit, e->target,
                   e->kind == ATK_MELEE ? "MELEE" : "SHOOT", e->roll, e->roll2, e->need, e->hit, e->dmg);
    case EV_CHARGE:
        return put(buf, sz, "EV_CHARGE %u %d %d %d %d %d %d %d %d %d\n", s, e->unit, e->target, e->x, e->y,
                   e->roll, e->roll2, e->need, e->hit, e->dmg);
    case EV_HEAL:     return put(buf, sz, "EV_HEAL %u %d %d %d\n", s, e->unit, e->target, e->amount);
    case EV_AIM:      return put(buf, sz, "EV_AIM %u %d\n", s, e->unit);
    case EV_MARK:     return put(buf, sz, "EV_MARK %u %d %d\n", s, e->unit, e->target);
    case EV_END_ACT:  return put(buf, sz, "EV_END_ACT %u %d\n", s, e->unit);
    case EV_TIMEOUT:  return put(buf, sz, "EV_TIMEOUT %u %d\n", s, e->unit);
    case EV_ROUND:
        return put(buf, sz, "EV_ROUND %u %d %d %d\n", s, e->round, e->score0, e->score1);
    case EV_GAME_OVER:
        return put(buf, sz, "GAME_OVER %u %d %s\n", s, e->winner_seat,
                   over_reason_name(e->reason));
    }
    return -1;
}

int fmt_snapshot(char *buf, size_t sz, const GameState *g)
{
    int n = put(buf, sz, "SNAPSHOT %u %d %d %d %d %d %d %d %d %d", g->last_seq, g->map.id, g->round,
                g->turn_seat, g->active_unit, g->ap, g->moved, g->aimed, g->score[0], g->score[1]);
    if (n < 0)
        return -1;
    for (int i = 0; i < NUM_UNITS; i++) {
        const Unit *u = &g->units[i];
        int m = put(buf + n, sz - n, " %d,%d,%s,%d,%d,%d,%d,%d", u->id, u->owner_seat,
                    UNIT_STATS[u->type].name, u->x, u->y, u->hp, u->done, u->marked);
        if (m < 0)
            return -1;
        n += m;
    }
    int m = put(buf + n, sz - n, "\n");
    return m < 0 ? -1 : n + m;
}

int fmt_err(char *buf, size_t sz, ErrCode e, const char *message)
{
    return put(buf, sz, "ERR %s %s\n", err_name(e), message && *message ? message : "-");
}

int fmt_srv(char *buf, size_t sz, const SrvMsg *m)
{
    switch (m->type) {
    case SM_WELCOME:       return put(buf, sz, "WELCOME %d %s\n", m->player_id, m->token);
    case SM_ROOM_JOINED:   return put(buf, sz, "ROOM_JOINED %d %d\n", m->room_id, m->seat);
    case SM_PLAYER_JOINED: return put(buf, sz, "PLAYER_JOINED %s\n", m->name);
    case SM_PLAYER_LEFT:   return put(buf, sz, "PLAYER_LEFT %s %s\n", m->name, m->reason);
    case SM_PLAYER_DISCONNECTED: return put(buf, sz, "PLAYER_DISCONNECTED %s %d\n", m->name, m->seconds);
    case SM_PLAYER_BACK:   return put(buf, sz, "PLAYER_BACK %s\n", m->name);
    case SM_TIMER:         return put(buf, sz, "TIMER %d %d\n", m->limit, m->seconds);
    case SM_SNAPSHOT:      return fmt_snapshot(buf, sz, &m->snap);
    case SM_EVENT:         return fmt_event(buf, sz, &m->ev);
    case SM_ERR:           return fmt_err(buf, sz, m->err, m->message);
    case SM_PONG:          return put(buf, sz, "PONG\n");
    }
    return -1;
}

static int parse_unit(const char *s, Unit *u)
{
    char tmp[64];
    if (strlen(s) >= sizeof(tmp))
        return 0;
    strcpy(tmp, s);

    char *f[8];
    int nf = 0;
    char *save = NULL;
    for (char *tok = strtok_r(tmp, ",", &save); tok && nf < 8; tok = strtok_r(NULL, ",", &save))
        f[nf++] = tok;
    if (nf != 8 || strtok_r(NULL, ",", &save))
        return 0;

    int type = -1;
    for (int t = 0; t < UNIT_TYPE_COUNT; t++)
        if (strcmp(f[2], UNIT_STATS[t].name) == 0)
            type = t;
    if (type < 0)
        return 0;
    u->type = (UnitType)type;
    return to_int(f[0], &u->id) && to_int(f[1], &u->owner_seat) && to_int(f[3], &u->x) &&
           to_int(f[4], &u->y) && to_int(f[5], &u->hp) && to_int(f[6], &u->done) &&
           to_int(f[7], &u->marked);
}

static int parse_snapshot(const Args *a, GameState *g)
{
    if (a->argc != 11 + NUM_UNITS)
        return 0;
    int seq;
    memset(g, 0, sizeof(*g));
    g->winner_seat = -1;
    if (!to_int(a->argv[1], &seq) || !to_int(a->argv[2], &g->map.id) ||
        !to_int(a->argv[3], &g->round) || !to_int(a->argv[4], &g->turn_seat) ||
        !to_int(a->argv[5], &g->active_unit) || !to_int(a->argv[6], &g->ap) ||
        !to_int(a->argv[7], &g->moved) || !to_int(a->argv[8], &g->aimed) ||
        !to_int(a->argv[9], &g->score[0]) || !to_int(a->argv[10], &g->score[1]))
        return 0;
    g->last_seq = (uint32_t)seq;
    for (int i = 0; i < NUM_UNITS; i++) {
        Unit u;
        if (!parse_unit(a->argv[11 + i], &u) || u.id < 0 || u.id >= NUM_UNITS)
            return 0;
        g->units[u.id] = u;
    }
    return 1;
}

static int parse_event(const Args *a, Event *e)
{
    const char *t = a->argv[0];
    int seq = 0;
    memset(e, 0, sizeof(*e));
    if (a->argc < 2 || !to_int(a->argv[1], &seq) || seq < 0)
        return 0;
    e->seq = (uint32_t)seq;

    if (strcmp(t, "EV_ACTIVATE") == 0) {
        e->type = EV_ACTIVATE;
        return ints(a, 2, 1, (int *[]){&e->unit});
    }
    if (strcmp(t, "EV_MOVE") == 0) {
        e->type = EV_MOVE;
        return ints(a, 2, 3, (int *[]){&e->unit, &e->x, &e->y});
    }
    if (strcmp(t, "EV_ATTACK") == 0) {
        e->type = EV_ATTACK;
        if (a->argc != 10)
            return 0;
        if (strcmp(a->argv[4], "SHOOT") == 0)
            e->kind = ATK_SHOOT;
        else if (strcmp(a->argv[4], "MELEE") == 0)
            e->kind = ATK_MELEE;
        else
            return 0;
        return to_int(a->argv[2], &e->unit) && to_int(a->argv[3], &e->target) &&
               to_int(a->argv[5], &e->roll) && to_int(a->argv[6], &e->roll2) &&
               to_int(a->argv[7], &e->need) && to_int(a->argv[8], &e->hit) && to_int(a->argv[9], &e->dmg);
    }
    if (strcmp(t, "EV_CHARGE") == 0) {
        e->type = EV_CHARGE;
        e->kind = ATK_MELEE;
        return ints(a, 2, 9, (int *[]){&e->unit, &e->target, &e->x, &e->y, &e->roll, &e->roll2, &e->need,
                                        &e->hit, &e->dmg});
    }
    if (strcmp(t, "EV_HEAL") == 0) {
        e->type = EV_HEAL;
        return ints(a, 2, 3, (int *[]){&e->unit, &e->target, &e->amount});
    }
    if (strcmp(t, "EV_AIM") == 0) {
        e->type = EV_AIM;
        return ints(a, 2, 1, (int *[]){&e->unit});
    }
    if (strcmp(t, "EV_MARK") == 0) {
        e->type = EV_MARK;
        return ints(a, 2, 2, (int *[]){&e->unit, &e->target});
    }
    if (strcmp(t, "EV_END_ACT") == 0) {
        e->type = EV_END_ACT;
        return ints(a, 2, 1, (int *[]){&e->unit});
    }
    if (strcmp(t, "EV_TIMEOUT") == 0) {
        e->type = EV_TIMEOUT;
        return ints(a, 2, 1, (int *[]){&e->unit});
    }
    if (strcmp(t, "EV_ROUND") == 0) {
        e->type = EV_ROUND;
        return ints(a, 2, 3, (int *[]){&e->round, &e->score0, &e->score1});
    }
    if (strcmp(t, "GAME_OVER") == 0) {
        e->type = EV_GAME_OVER;
        if (a->argc != 4 || !to_int(a->argv[2], &e->winner_seat))
            return 0;
        for (int r = OVER_WIPEOUT; r <= OVER_DISCONNECT; r++)
            if (strcmp(a->argv[3], over_reason_name((OverReason)r)) == 0) {
                e->reason = (OverReason)r;
                return 1;
            }
        return 0;
    }
    return 0;
}

ErrCode parse_srv(const char *line, SrvMsg *m)
{
    Args a;
    if (!split_copy(line, &a))
        return E_PARSE;
    memset(m, 0, sizeof(*m));
    const char *t = a.argv[0];
    int ok;

    if (strcmp(t, "WELCOME") == 0) {
        m->type = SM_WELCOME;
        ok = a.argc == 3 && to_int(a.argv[1], &m->player_id) && valid_token(a.argv[2]);
        if (ok)
            strcpy(m->token, a.argv[2]);
    } else if (strcmp(t, "ROOM_JOINED") == 0) {
        m->type = SM_ROOM_JOINED;
        ok = ints(&a, 1, 2, (int *[]){&m->room_id, &m->seat});
    } else if (strcmp(t, "PLAYER_JOINED") == 0) {
        m->type = SM_PLAYER_JOINED;
        ok = a.argc == 2 && valid_name(a.argv[1]);
        if (ok)
            strcpy(m->name, a.argv[1]);
    } else if (strcmp(t, "PLAYER_LEFT") == 0) {
        m->type = SM_PLAYER_LEFT;
        ok = a.argc == 3 && valid_name(a.argv[1]) && strlen(a.argv[2]) < sizeof(m->reason);
        if (ok) {
            strcpy(m->name, a.argv[1]);
            strcpy(m->reason, a.argv[2]);
        }
    } else if (strcmp(t, "PLAYER_DISCONNECTED") == 0) {
        m->type = SM_PLAYER_DISCONNECTED;
        ok = a.argc == 3 && valid_name(a.argv[1]) && to_int(a.argv[2], &m->seconds);
        if (ok)
            strcpy(m->name, a.argv[1]);
    } else if (strcmp(t, "PLAYER_BACK") == 0) {
        m->type = SM_PLAYER_BACK;
        ok = a.argc == 2 && valid_name(a.argv[1]);
        if (ok)
            strcpy(m->name, a.argv[1]);
    } else if (strcmp(t, "TIMER") == 0) {
        m->type = SM_TIMER;
        ok = ints(&a, 1, 2, (int *[]){&m->limit, &m->seconds});
    } else if (strcmp(t, "SNAPSHOT") == 0) {
        m->type = SM_SNAPSHOT;
        ok = parse_snapshot(&a, &m->snap);
    } else if (strcmp(t, "ERR") == 0) {
        m->type = SM_ERR;
        ok = a.argc >= 2;
        m->err = E_PARSE;
        if (ok) {
            for (int e = OK; e <= E_ROOM_FULL; e++)
                if (strcmp(a.argv[1], err_name((ErrCode)e)) == 0)
                    m->err = (ErrCode)e;
            if (a.argc >= 3)
                snprintf(m->message, sizeof(m->message), "%s", a.argv[2]);
        }
    } else if (strcmp(t, "PONG") == 0) {
        m->type = SM_PONG;
        ok = a.argc == 1;
    } else {
        m->type = SM_EVENT;
        ok = parse_event(&a, &m->ev);
    }
    return ok ? OK : E_PARSE;
}
