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
        session_closed(&a->s);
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
    case CMD_END_ACTIVATION: session_end(s); break;
    default: break;
    }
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
            session_closed(s);
        session_tick(s, (long)(now_ms() / 1000));
    }

    if (s->phase == PH_LOBBY && !a->did_auto_room) {
        if (a->auto_create) {
            session_create_room(s);
            a->did_auto_room = 1;
        } else if (a->auto_join > 0) {
            session_join_room(s, a->auto_join);
            a->did_auto_room = 1;
        }
    }
    if (s->phase == PH_ROOM && a->auto_ready && s->opponent[0] && !s->ready_sent)
        session_ready(s);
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
