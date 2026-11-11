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
    [CMD_SKILL] = "SKILL",
    [CMD_END_ACTIVATION] = "END_ACTIVATION",
    [CMD_PASS] = "PASS",
    [CMD_PICK_FACTION] = "PICK_FACTION",
    [CMD_SYNC] = "SYNC",
    [CMD_LEAVE] = "LEAVE",
    [CMD_PING] = "PING",
    [CMD_LIST_ROOMS] = "LIST_ROOMS",
    [CMD_PICK_MODE] = "PICK_MODE",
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
    case CMD_SKILL:
        ok = ints(&a, 1, 2, (int *[]){&c->unit, &c->target});
        break;
    case CMD_CHARGE:
        ok = ints(&a, 1, 4, (int *[]){&c->unit, &c->target, &c->x, &c->y});
        break;
    case CMD_PICK_FACTION:
        ok = a.argc == 2 && (c->faction = faction_from_name(a.argv[1])) >= 0;
        break;
    case CMD_PICK_MODE:
        ok = a.argc == 2 && (c->mode = mode_from_name(a.argv[1])) >= 0;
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
    case CMD_MARK:
    case CMD_SKILL:          return put(buf, sz, "%s %d %d\n", n, c->unit, c->target);
    case CMD_CHARGE:         return put(buf, sz, "%s %d %d %d %d\n", n, c->unit, c->target, c->x, c->y);
    case CMD_PICK_FACTION:   return put(buf, sz, "%s %s\n", n, FACTIONS[c->faction].name);
    case CMD_PICK_MODE:      return put(buf, sz, "%s %s\n", n, mode_name((GameMode)c->mode));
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
        return put(buf, sz, "EV_ATTACK %u %d %d %s %d %d %d %d %d %d %d\n", s, e->unit, e->target,
                   e->kind == ATK_MELEE ? "MELEE" : "SHOOT", e->roll, e->roll2, e->reroll, e->need, e->hit, e->dmg,
                   e->splash);
    case EV_CHARGE:
        return put(buf, sz, "EV_CHARGE %u %d %d %d %d %d %d %d %d %d %d %d\n", s, e->unit, e->target, e->x, e->y,
                   e->roll, e->roll2, e->reroll, e->need, e->hit, e->dmg, e->splash);
    case EV_HEAL:     return put(buf, sz, "EV_HEAL %u %d %d %d\n", s, e->unit, e->target, e->amount);
    case EV_AIM:      return put(buf, sz, "EV_AIM %u %d\n", s, e->unit);
    case EV_MARK:     return put(buf, sz, "EV_MARK %u %d %d\n", s, e->unit, e->target);
    case EV_SKILL:
        return put(buf, sz, "EV_SKILL %u %d %d %d %d\n", s, e->unit, e->target, e->amount, e->aux);
    case EV_END_ACT:  return put(buf, sz, "EV_END_ACT %u %d\n", s, e->unit);
    case EV_PASS:     return put(buf, sz, "EV_PASS %u\n", s);
    case EV_TIMEOUT:  return put(buf, sz, "EV_TIMEOUT %u %d\n", s, e->unit);
    case EV_FUMBLE:   return put(buf, sz, "EV_FUMBLE %u %d %d %d %d\n", s, e->unit, e->aux, e->target, e->amount);
    case EV_KNOCK:
        return put(buf, sz, "EV_KNOCK %u %d %d %d %d %d %d\n", s, e->unit, e->x, e->y, e->aux, e->target, e->amount);
    case EV_ROUND:
        return put(buf, sz, "EV_ROUND %u %d %d %d\n", s, e->round, e->score0, e->score1);
    case EV_GAME_OVER:
        return put(buf, sz, "GAME_OVER %u %d %s\n", s, e->winner_seat,
                   over_reason_name(e->reason));
    }
    return -1;
}

/* SNAPSHOT <seq> <map> <round> <turn> <active> <ap> <counter> <moved> <aimed> <shots> <melees>
 *          <faction0> <faction1> <mode> <quota> <score0> <score1> <unit> ...
 * unit = id,type,x,y,hp,done,marked,infected,countered,buff_need,buff_dmg,move_bonus,skill_used
 * 只列出有的隊員（空位不列）；所屬席位由 id 決定 */
#define SNAP_HEAD 18
#define UNIT_FIELDS 13

int fmt_snapshot(char *buf, size_t sz, const GameState *g)
{
    int n = put(buf, sz, "SNAPSHOT %u %d %d %d %d %d %d %d %d %d %d %s %s %s %d %d %d", g->last_seq, g->map.id,
                g->round, g->turn_seat, g->active_unit, g->ap, g->counter, g->moved, g->aimed, g->shots, g->melees,
                FACTIONS[g->faction[0]].name, FACTIONS[g->faction[1]].name, mode_name(g->mode), g->quota, g->score[0],
                g->score[1]);
    if (n < 0)
        return -1;
    for (int i = 0; i < NUM_UNITS; i++) {
        const Unit *u = &g->units[i];
        if (!u->present)
            continue;
        int m = put(buf + n, sz - n, " %d,%s,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d", u->id, UNIT_STATS[u->type].name, u->x,
                    u->y, u->hp, u->done, u->marked, u->infected, u->countered, u->buff_need, u->buff_dmg,
                    u->move_bonus, u->skill_used);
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
    case SM_FACTION:       return put(buf, sz, "FACTION %d %s\n", m->seat, FACTIONS[m->faction].name);
    case SM_MODE:          return put(buf, sz, "MODE %s\n", mode_name((GameMode)m->mode));
    case SM_SNAPSHOT:      return fmt_snapshot(buf, sz, &m->snap);
    case SM_EVENT:         return fmt_event(buf, sz, &m->ev);
    case SM_ERR:           return fmt_err(buf, sz, m->err, m->message);
    case SM_PONG:          return put(buf, sz, "PONG\n");
    case SM_ROOMS: {
        int n = put(buf, sz, "ROOMS %d", m->room_n);
        for (int i = 0; i < m->room_n && n >= 0; i++) {
            int k = put(buf + n, sz - n, " %d %s", m->room_ids[i], m->room_host[i]);
            n = k < 0 ? -1 : n + k;
        }
        if (n < 0)
            return -1;
        int k = put(buf + n, sz - n, "\n");
        return k < 0 ? -1 : n + k;
    }
    }
    return -1;
}

static int parse_unit(const char *s, Unit *u)
{
    char tmp[128];
    if (strlen(s) >= sizeof(tmp))
        return 0;
    strcpy(tmp, s);

    char *f[UNIT_FIELDS];
    int nf = 0;
    char *save = NULL;
    for (char *tok = strtok_r(tmp, ",", &save); tok && nf < UNIT_FIELDS; tok = strtok_r(NULL, ",", &save))
        f[nf++] = tok;
    if (nf != UNIT_FIELDS || strtok_r(NULL, ",", &save))
        return 0;

    memset(u, 0, sizeof(*u));
    int type = -1;
    for (int t = 0; t < UNIT_TYPE_COUNT; t++)
        if (strcmp(f[1], UNIT_STATS[t].name) == 0)
            type = t;
    if (type < 0 || !to_int(f[0], &u->id) || u->id < 0 || u->id >= NUM_UNITS)
        return 0;
    u->type = (UnitType)type;
    u->present = 1;
    u->owner_seat = seat_of_unit(u->id);
    int *dst[] = {&u->x, &u->y, &u->hp, &u->done, &u->marked, &u->infected, &u->countered,
                  &u->buff_need, &u->buff_dmg, &u->move_bonus, &u->skill_used};
    for (int i = 0; i < UNIT_FIELDS - 2; i++)
        if (!to_int(f[2 + i], dst[i]))
            return 0;
    return 1;
}

static int parse_snapshot(const Args *a, GameState *g)
{
    if (a->argc < SNAP_HEAD || a->argc > SNAP_HEAD + NUM_UNITS)
        return 0;
    int seq;
    memset(g, 0, sizeof(*g));
    g->winner_seat = -1;
    int *head[] = {&seq, &g->map.id, &g->round, &g->turn_seat, &g->active_unit, &g->ap, &g->counter,
                   &g->moved, &g->aimed, &g->shots, &g->melees};
    for (int i = 0; i < 11; i++)
        if (!to_int(a->argv[1 + i], head[i]))
            return 0;
    int f0 = faction_from_name(a->argv[12]), f1 = faction_from_name(a->argv[13]);
    int md = mode_from_name(a->argv[14]);
    if (f0 < 0 || f1 < 0 || md < 0 || !to_int(a->argv[15], &g->quota) || !to_int(a->argv[16], &g->score[0]) ||
        !to_int(a->argv[17], &g->score[1]))
        return 0;
    g->mode = (GameMode)md;
    g->faction[0] = (Faction)f0;
    g->faction[1] = (Faction)f1;
    g->last_seq = (uint32_t)seq;
    for (int i = 0; i < NUM_UNITS; i++) { /* 空位也要有 id 與席位 */
        g->units[i].id = i;
        g->units[i].owner_seat = seat_of_unit(i);
    }
    for (int i = SNAP_HEAD; i < a->argc; i++) {
        Unit u;
        if (!parse_unit(a->argv[i], &u))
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
    e->splash = -1;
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
        if (a->argc != 12)
            return 0;
        if (strcmp(a->argv[4], "SHOOT") == 0)
            e->kind = ATK_SHOOT;
        else if (strcmp(a->argv[4], "MELEE") == 0)
            e->kind = ATK_MELEE;
        else
            return 0;
        int *dst[] = {&e->roll, &e->roll2, &e->reroll, &e->need, &e->hit, &e->dmg, &e->splash};
        if (!to_int(a->argv[2], &e->unit) || !to_int(a->argv[3], &e->target))
            return 0;
        for (int i = 0; i < 7; i++)
            if (!to_int(a->argv[5 + i], dst[i]))
                return 0;
        return 1;
    }
    if (strcmp(t, "EV_CHARGE") == 0) {
        e->type = EV_CHARGE;
        e->kind = ATK_MELEE;
        return ints(a, 2, 11, (int *[]){&e->unit, &e->target, &e->x, &e->y, &e->roll, &e->roll2, &e->reroll,
                                         &e->need, &e->hit, &e->dmg, &e->splash});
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
    if (strcmp(t, "EV_SKILL") == 0) {
        e->type = EV_SKILL;
        return ints(a, 2, 4, (int *[]){&e->unit, &e->target, &e->amount, &e->aux});
    }
    if (strcmp(t, "EV_END_ACT") == 0) {
        e->type = EV_END_ACT;
        return ints(a, 2, 1, (int *[]){&e->unit});
    }
    if (strcmp(t, "EV_PASS") == 0) {
        e->type = EV_PASS;
        return a->argc == 2;
    }
    if (strcmp(t, "EV_FUMBLE") == 0) {
        e->type = EV_FUMBLE;
        return ints(a, 2, 4, (int *[]){&e->unit, &e->aux, &e->target, &e->amount});
    }
    if (strcmp(t, "EV_KNOCK") == 0) {
        e->type = EV_KNOCK;
        return ints(a, 2, 6, (int *[]){&e->unit, &e->x, &e->y, &e->aux, &e->target, &e->amount});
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
        for (int r = OVER_WIPEOUT; r <= OVER_COMMANDER; r++)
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
    } else if (strcmp(t, "MODE") == 0) {
        m->type = SM_MODE;
        ok = a.argc == 2 && (m->mode = mode_from_name(a.argv[1])) >= 0;
    } else if (strcmp(t, "FACTION") == 0) {
        m->type = SM_FACTION;
        ok = a.argc == 3 && to_int(a.argv[1], &m->seat) && (m->faction = faction_from_name(a.argv[2])) >= 0;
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
    } else if (strcmp(t, "ROOMS") == 0) {
        m->type = SM_ROOMS;
        ok = a.argc >= 2 && to_int(a.argv[1], &m->room_n) && m->room_n >= 0 && m->room_n <= PROTO_MAX_ROOMS &&
             a.argc == 2 + 2 * m->room_n;
        for (int i = 0; ok && i < m->room_n; i++) {
            ok = to_int(a.argv[2 + 2 * i], &m->room_ids[i]) && valid_name(a.argv[3 + 2 * i]);
            if (ok)
                strcpy(m->room_host[i], a.argv[3 + 2 * i]);
        }
    } else {
        m->type = SM_EVENT;
        ok = parse_event(&a, &m->ev);
    }
    return ok ? OK : E_PARSE;
}
