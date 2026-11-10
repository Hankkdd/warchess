#include "lobby.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define LOG(...) (fprintf(stderr, "[server] " __VA_ARGS__), fputc('\n', stderr))

void lobby_init(Lobby *L, const Map *map, int heartbeat_timeout)
{
    memset(L, 0, sizeof(*L));
    pthread_mutex_init(&L->mu, NULL);
    L->next_room_id = 1;
    L->next_player_id = 1;
    L->heartbeat_timeout = heartbeat_timeout;
    L->map = *map;
}

/* ---- 送訊息：只放進佇列 ---- */

static void send_raw(Client *c, const char *buf, int n)
{
    if (n <= 0)
        return;
    if (outbox_push(&c->out, buf, (size_t)n) != 0)
        shutdown(c->fd, SHUT_RDWR); /* 佇列滿了：對方卡死，讓 reader 收尾 */
}

static void send_srv(Client *c, const SrvMsg *m)
{
    char buf[PROTO_MAX_LINE];
    send_raw(c, buf, fmt_srv(buf, sizeof(buf), m));
}

void client_send_err(Client *c, ErrCode e, const char *message)
{
    char buf[PROTO_MAX_LINE];
    send_raw(c, buf, fmt_err(buf, sizeof(buf), e, message));
}

static void send_snapshot(Client *c, const GameState *g)
{
    char buf[PROTO_MAX_LINE];
    send_raw(c, buf, fmt_snapshot(buf, sizeof(buf), g));
}

/* 呼叫時要拿著房間鎖 */
static void broadcast_events(Room *r, const EventList *out)
{
    for (int i = 0; i < out->n; i++) {
        char buf[PROTO_MAX_LINE];
        int n = fmt_event(buf, sizeof(buf), &out->ev[i]);
        for (int s = 0; s < NUM_SEATS; s++)
            if (r->seats[s])
                send_raw(r->seats[s], buf, n);
    }
}

/* ---- writer thread ---- */

static void *writer_main(void *arg)
{
    Client *c = arg;
    OutMsg *m;
    while ((m = outbox_pop(&c->out))) {
        size_t off = 0;
        while (off < m->len) {
            ssize_t k = send(c->fd, m->data + off, m->len - off, MSG_NOSIGNAL);
            if (k <= 0)
                break;
            off += (size_t)k;
        }
        int failed = off < m->len;
        free(m);
        if (failed) {
            shutdown(c->fd, SHUT_RDWR);
            outbox_close(&c->out); /* 之後的訊息都丟掉 */
        }
    }
    return NULL;
}

/* ---- 連線 ---- */

Client *client_new(Lobby *L, int fd)
{
    Client *c = calloc(1, sizeof(*c));
    if (!c)
        return NULL;
    c->fd = fd;
    c->seat = -1;
    atomic_store(&c->last_seen, (long)time(NULL));
    outbox_init(&c->out);
    if (pthread_create(&c->writer, NULL, writer_main, c) != 0) {
        outbox_destroy(&c->out);
        free(c);
        return NULL;
    }

    pthread_mutex_lock(&L->mu);
    c->id = L->next_player_id++;
    c->next = L->clients;
    L->clients = c;
    pthread_mutex_unlock(&L->mu);
    return c;
}

/* ---- 房間 ---- */

static Room *find_room(Lobby *L, int id)
{
    for (Room *r = L->rooms; r; r = r->next)
        if (r->id == id)
            return r;
    return NULL;
}

static void unlink_room(Lobby *L, Room *r)
{
    for (Room **pp = &L->rooms; *pp; pp = &(*pp)->next)
        if (*pp == r) {
            *pp = r->next;
            return;
        }
}

static void do_create(Lobby *L, Client *c)
{
    if (c->room) {
        client_send_err(c, E_BAD_STATE, "already_in_room");
        return;
    }
    Room *r = calloc(1, sizeof(*r));
    if (!r) {
        client_send_err(c, E_BAD_STATE, "out_of_memory");
        return;
    }
    pthread_mutex_init(&r->mu, NULL);
    r->state = ROOM_WAITING;
    r->seats[0] = c;

    pthread_mutex_lock(&L->mu);
    r->id = L->next_room_id++;
    r->next = L->rooms;
    L->rooms = r;
    c->room = r;
    c->seat = 0;
    pthread_mutex_unlock(&L->mu);

    LOG("%s 開了房間 %d", c->name, r->id);
    send_srv(c, &(SrvMsg){.type = SM_ROOM_JOINED, .room_id = r->id, .seat = 0});
}

static void do_join(Lobby *L, Client *c, int room_id)
{
    if (c->room) {
        client_send_err(c, E_BAD_STATE, "already_in_room");
        return;
    }

    /* 在大廳鎖內檢查並佔位：兩人搶最後一個位子時，後到的人收到 ROOM_FULL */
    pthread_mutex_lock(&L->mu);
    Room *r = find_room(L, room_id);
    if (!r) {
        pthread_mutex_unlock(&L->mu);
        client_send_err(c, E_NO_SUCH_ROOM, "no_such_room");
        return;
    }
    pthread_mutex_lock(&r->mu);
    int seat = !r->seats[0] ? 0 : !r->seats[1] ? 1 : -1;
    if (r->state != ROOM_WAITING || seat < 0) {
        pthread_mutex_unlock(&r->mu);
        pthread_mutex_unlock(&L->mu);
        client_send_err(c, E_ROOM_FULL, "room_full");
        return;
    }
    r->seats[seat] = c;
    c->room = r;
    c->seat = seat;

    send_srv(c, &(SrvMsg){.type = SM_ROOM_JOINED, .room_id = r->id, .seat = seat});
    Client *other = r->seats[1 - seat];
    if (other) {
        SrvMsg pj = {.type = SM_PLAYER_JOINED};
        strcpy(pj.name, c->name);
        send_srv(other, &pj);
        strcpy(pj.name, other->name);
        send_srv(c, &pj);
    }
    pthread_mutex_unlock(&r->mu);
    pthread_mutex_unlock(&L->mu);
    LOG("%s 加入房間 %d（席位 %d）", c->name, room_id, seat);
}

static void do_ready(Client *c, Lobby *L)
{
    Room *r = c->room;
    if (!r) {
        client_send_err(c, E_BAD_STATE, "not_in_room");
        return;
    }
    pthread_mutex_lock(&r->mu);
    if (r->state != ROOM_WAITING) {
        pthread_mutex_unlock(&r->mu);
        client_send_err(c, E_BAD_STATE, "not_waiting");
        return;
    }
    r->ready[c->seat] = 1;
    if (r->seats[0] && r->seats[1] && r->ready[0] && r->ready[1]) {
        r->dice_seed = (unsigned)time(NULL) ^ ((unsigned)r->id * 2654435761u);
        match_start(&r->match, &L->map, roll_rand_r, &r->dice_seed);
        r->state = ROOM_PLAYING;
        for (int s = 0; s < NUM_SEATS; s++)
            send_snapshot(r->seats[s], &r->match.g);
        LOG("房間 %d 開戰：%s vs %s", r->id, r->seats[0]->name, r->seats[1]->name);
    }
    pthread_mutex_unlock(&r->mu);
}

static void do_sync(Client *c)
{
    Room *r = c->room;
    if (!r) {
        client_send_err(c, E_BAD_STATE, "not_in_room");
        return;
    }
    pthread_mutex_lock(&r->mu);
    if (r->state == ROOM_WAITING)
        client_send_err(c, E_BAD_STATE, "not_started");
    else
        send_snapshot(c, &r->match.g);
    pthread_mutex_unlock(&r->mu);
}

static void do_game(Client *c, const Cmd *cmd)
{
    Room *r = c->room;
    if (!r) {
        client_send_err(c, E_BAD_STATE, "not_in_room");
        return;
    }
    pthread_mutex_lock(&r->mu);
    if (r->state != ROOM_PLAYING) {
        /* 包括對局已經結束（對手剛投降或斷線）的情況 */
        pthread_mutex_unlock(&r->mu);
        client_send_err(c, E_BAD_STATE, "not_playing");
        return;
    }
    EventList out;
    ErrCode e = match_command(&r->match, c->seat, cmd, &out);
    if (e != OK) {
        client_send_err(c, e, "rejected");
    } else {
        broadcast_events(r, &out);
        if (r->match.g.over) {
            r->state = ROOM_OVER;
            LOG("房間 %d 結束，勝方席位 %d", r->id, r->match.g.winner_seat);
        }
    }
    pthread_mutex_unlock(&r->mu);
}

/* 主動離開或斷線。對局中視為判負。reason 是 PLAYER_LEFT 的 leave / disconnect */
static void leave_room(Lobby *L, Client *c, const char *reason, OverReason over)
{
    Room *r = c->room;
    if (!r)
        return;

    pthread_mutex_lock(&L->mu);
    pthread_mutex_lock(&r->mu);
    Client *other = r->seats[1 - c->seat];

    EventList out = {.n = 0};
    if (r->state == ROOM_PLAYING) {
        match_forfeit(&r->match, c->seat, over, &out);
        r->state = ROOM_OVER;
    }
    r->seats[c->seat] = NULL;
    r->ready[0] = r->ready[1] = 0;

    if (other) {
        SrvMsg pl = {.type = SM_PLAYER_LEFT};
        strcpy(pl.name, c->name);
        snprintf(pl.reason, sizeof(pl.reason), "%s", reason);
        send_srv(other, &pl);
    }
    broadcast_events(r, &out); /* 這時只剩對手在房裡 */

    int empty = !r->seats[0] && !r->seats[1];
    if (empty)
        unlink_room(L, r);
    int room_id = r->id; /* 放鎖之後 r 可能已經被對手釋放，不能再讀 */
    pthread_mutex_unlock(&r->mu);
    pthread_mutex_unlock(&L->mu);

    LOG("%s 離開房間 %d（%s）", c->name, room_id, reason);
    c->room = NULL;
    c->seat = -1;
    if (empty) {
        /* 已經從列表拿掉、房裡也沒人，不會再有別的 thread 碰到它 */
        pthread_mutex_destroy(&r->mu);
        free(r);
    }
}

/* ---- 指令分派 ---- */

void client_handle_line(Lobby *L, Client *c, const char *line)
{
    atomic_store(&c->last_seen, (long)time(NULL));

    Cmd cmd;
    if (parse_cmd(line, &cmd) != OK) {
        client_send_err(c, E_PARSE, "bad_message");
        return;
    }

    if (cmd.type == CMD_PING) {
        send_srv(c, &(SrvMsg){.type = SM_PONG});
        return;
    }

    if (!c->has_hello) {
        if (cmd.type != CMD_HELLO) {
            client_send_err(c, E_BAD_STATE, "hello_first");
            return;
        }
        c->has_hello = 1;
        strcpy(c->name, cmd.name);
        LOG("玩家 %d 登記為 %s", c->id, c->name);
        send_srv(c, &(SrvMsg){.type = SM_WELCOME, .player_id = c->id});
        return;
    }

    switch (cmd.type) {
    case CMD_HELLO:
        client_send_err(c, E_BAD_STATE, "already_hello");
        break;
    case CMD_CREATE_ROOM:
        do_create(L, c);
        break;
    case CMD_JOIN_ROOM:
        do_join(L, c, cmd.room_id);
        break;
    case CMD_READY:
        do_ready(c, L);
        break;
    case CMD_SYNC:
        do_sync(c);
        break;
    case CMD_LEAVE:
        if (!c->room)
            client_send_err(c, E_BAD_STATE, "not_in_room");
        else
            leave_room(L, c, "leave", OVER_SURRENDER);
        break;
    case CMD_ACTIVATE:
    case CMD_MOVE:
    case CMD_SHOOT:
    case CMD_MELEE:
    case CMD_CHARGE:
    case CMD_AIM:
    case CMD_HEAL:
    case CMD_MARK:
    case CMD_END_ACTIVATION:
        do_game(c, &cmd);
        break;
    case CMD_PING:
        break; /* 上面處理過 */
    }
}

void client_disconnect(Lobby *L, Client *c)
{
    leave_room(L, c, "disconnect", OVER_DISCONNECT);

    pthread_mutex_lock(&L->mu);
    for (Client **pp = &L->clients; *pp; pp = &(*pp)->next)
        if (*pp == c) {
            *pp = c->next;
            break;
        }
    pthread_mutex_unlock(&L->mu);

    LOG("玩家 %d（%s）斷線", c->id, c->has_hello ? c->name : "-");
    outbox_close(&c->out);
    pthread_join(c->writer, NULL); /* 等剩下的訊息（例如 ERR）送完 */
    close(c->fd);
    outbox_destroy(&c->out);
    free(c);
}

void lobby_check_heartbeats(Lobby *L)
{
    if (L->heartbeat_timeout <= 0)
        return;
    long now = (long)time(NULL);
    pthread_mutex_lock(&L->mu);
    for (Client *c = L->clients; c; c = c->next)
        if (now - atomic_load(&c->last_seen) > L->heartbeat_timeout)
            shutdown(c->fd, SHUT_RDWR); /* reader 的 recv 會回傳 0，由它收尾 */
    pthread_mutex_unlock(&L->mu);
}
