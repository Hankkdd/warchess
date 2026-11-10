#include "app.h"

#include <stdio.h>
#include <time.h>

#include "bot.h"

long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void send_to_server(void *ctx, const Cmd *c)
{
    App *a = ctx;
    char buf[PROTO_MAX_LINE];
    int n = fmt_cmd(buf, sizeof(buf), c);
    if (n > 0 && a->connected && conn_send(&a->conn, buf, n) != 0)
        conn_abort(&a->conn); /* 讓連線斷掉，由 app_pump 統一處理 */
}

int app_connect(App *a, const Map *map, const char *name, const char *host, int port)
{
    session_init(&a->s, map, name, send_to_server, a);
    if (conn_open(&a->conn, host, port) != 0) {
        session_closed(&a->s);
        snprintf(a->s.status, sizeof(a->s.status), "連不上 %s:%d", host, port);
        return -1;
    }
    a->connected = 1;
    snprintf(a->host, sizeof(a->host), "%s", host);
    a->port = port;
    session_start(&a->s, (long)(now_ms() / 1000));
    return 0;
}

static void run_bot(App *a)
{
    Session *s = &a->s;
    if (!session_my_turn(s))
        return;
    long long t = now_ms();
    if (t - a->last_bot_ms < a->bot_delay_ms)
        return;
    a->last_bot_ms = t;

    Cmd c = bot_pick(&s->g, &a->bot_seed);
    switch (c.type) {
    case CMD_ACTIVATE:       session_activate(s, c.unit); break;
    case CMD_MOVE:           session_move(s, c.x, c.y); break;
    case CMD_SHOOT:          session_shoot(s, c.target); break;
    case CMD_MELEE:          session_melee(s, c.target); break;
    case CMD_CHARGE:         session_charge(s, c.target, c.x, c.y); break;
    case CMD_AIM:            session_aim(s); break;
    case CMD_HEAL:           session_heal(s, c.target); break;
    case CMD_MARK:           session_mark(s, c.target); break;
    case CMD_SKILL:          session_skill(s, c.target); break;
    case CMD_PASS:           session_pass(s); break;
    case CMD_END_ACTIVATION: session_end(s); break;
    default: break;
    }
}

/* 斷線了：對局中就每秒試著重連，最多 RECONNECT_WINDOW_MS */
static void lost_connection(App *a)
{
    if (a->connected) {
        conn_close(&a->conn);
        a->connected = 0;
    }
    if (session_closed(&a->s) && a->reconnect_until == 0) {
        a->reconnect_until = now_ms() + RECONNECT_WINDOW_MS;
        a->next_try = now_ms() + 300;
    }
}

static void try_reconnect(App *a)
{
    long long t = now_ms();
    if (t > a->reconnect_until) {
        session_give_up(&a->s);
        a->reconnect_until = 0;
        return;
    }
    if (t < a->next_try)
        return;
    a->next_try = t + 1000;
    if (conn_open(&a->conn, a->host, a->port) != 0)
        return; /* server 還連不上，下一秒再試 */
    a->connected = 1;
    session_reconnect_start(&a->s, (long)(t / 1000));
}

void app_pump(App *a)
{
    Session *s = &a->s;
    if (a->connected) {
        char line[PROTO_MAX_LINE];
        int r;
        while ((r = conn_poll(&a->conn, line)) == 1)
            session_handle_line(s, line);
        if (r < 0)
            lost_connection(a);
        else
            session_tick(s, (long)(now_ms() / 1000));
    }
    if (s->phase == PH_RECONNECTING) {
        if (s->retry_reconnect && a->connected) {
            /* server 說舊連線還在：關掉這條，稍後再試 */
            conn_close(&a->conn);
            a->connected = 0;
            s->retry_reconnect = 0;
        }
        if (!a->connected)
            try_reconnect(a);
    } else {
        a->reconnect_until = 0;
        if (s->phase == PH_CLOSED && a->connected) {
            conn_close(&a->conn);
            a->connected = 0;
        }
    }

    if (s->phase == PH_LOBBY && !a->did_auto_room) {
        if (a->auto_ai) {
            session_create_ai_room(s);
            a->did_auto_room = 1;
        } else if (a->auto_create) {
            session_create_room(s);
            a->did_auto_room = 1;
        } else if (a->auto_join > 0) {
            session_join_room(s, a->auto_join);
            a->did_auto_room = 1;
        }
    }
    if (s->phase == PH_ROOM && a->auto_faction >= 0 && !a->picked) {
        session_pick_faction(s, (Faction)a->auto_faction); /* 要在準備之前選 */
        a->picked = 1;
    } else if (s->phase == PH_ROOM && a->auto_ready && s->opponent[0] && !s->ready_sent &&
               (a->auto_faction < 0 || s->faction[s->seat] == (Faction)a->auto_faction)) {
        session_ready(s); /* 等 server 確認陣營之後才按準備 */
    }
    if (s->phase != PH_ROOM)
        a->picked = 0;
    if (a->bot)
        run_bot(a);
    if (a->quit_on_over && (s->phase == PH_OVER || s->phase == PH_CLOSED))
        a->quit = 1;
}

void app_close(App *a)
{
    if (a->connected) {
        conn_close(&a->conn);
        a->connected = 0;
    }
}
