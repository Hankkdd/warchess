#include "lobby.h"
#include "ws.h"
#include "bot.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define LOG(...) (fprintf(stderr, "[server] " __VA_ARGS__), fputc('\n', stderr))

void lobby_init(Lobby *L, const Map *map, int heartbeat_timeout, int turn_limit, int grace, int ai_delay_ms)
{
    memset(L, 0, sizeof(*L));
    pthread_mutex_init(&L->mu, NULL);
    L->next_room_id = 1;
    L->next_player_id = 1;
    L->heartbeat_timeout = heartbeat_timeout;
    L->turn_limit = turn_limit;
    L->grace = grace;
    L->ai_delay_ms = ai_delay_ms;
    L->map = *map;
}

static long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* 重連用的 token：8 個十六進位字元，從 /dev/urandom 拿 */
static void make_token(char *out, int salt)
{
    unsigned v = 0;
    FILE *f = fopen("/dev/urandom", "rb");
    if (!f || fread(&v, sizeof(v), 1, f) != 1)
        v = (unsigned)time(NULL) * 2654435761u ^ (unsigned)salt * 40503u;
    if (f)
        fclose(f);
    snprintf(out, PROTO_TOKEN_LEN, "%08x", v);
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

/* 以下呼叫時都要拿著房間鎖 */

static void reset_turn_timer(Lobby *L, Room *r)
{
    r->turn_deadline_ms = L->turn_limit > 0 ? now_ms() + L->turn_limit * 1000LL : 0;
}

/* 剛拿到快照的人要知道這次啟動還剩幾秒 */
static void send_timer(Lobby *L, Room *r, Client *c)
{
    if (r->state != ROOM_PLAYING || L->turn_limit <= 0)
        return;
    long long left = (r->turn_deadline_ms - now_ms() + 999) / 1000;
    send_srv(c, &(SrvMsg){.type = SM_TIMER, .limit = L->turn_limit, .seconds = left < 0 ? 0 : (int)left});
}

#define AI_NAME "Bot"

/* 這一席有人（真人或 bot） */
static int seat_taken(const Room *r, int s)
{
    return r->seats[s] || r->ai_seat == s;
}

static int room_empty(const Room *r)
{
    for (int s = 0; s < NUM_SEATS; s++)
        if (r->seats[s] || r->reserve[s].active)
            return 0;
    return 1;
}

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

#define WS_PING_INTERVAL 3  /* 秒 */
#define WEB_FILE_TIMEOUT 120 /* 秒 */

/* ---- writer thread ---- */

static void *writer_main(void *arg)
{
    Client *c = arg;
    OutMsg *m;
    while ((m = outbox_pop(&c->out))) {
        if (c->ws && m->len == 0) {
            /* 長度 0 的訊息代表 WebSocket ping（一般訊息至少有換行，不會是空的） */
            static const uint8_t ping[2] = {0x89, 0x00};
            free(m);
            if (send(c->fd, ping, 2, MSG_NOSIGNAL) != 2) {
                shutdown(c->fd, SHUT_RDWR);
                outbox_close(&c->out);
            }
            continue;
        }
        if (c->ws) {
            /* 網頁版：每一則訊息包成一個 WebSocket 文字 frame */
            uint8_t hdr[10];
            int hl = ws_frame_header(hdr, m->len);
            if (send(c->fd, hdr, (size_t)hl, MSG_NOSIGNAL) != hl) {
                free(m);
                shutdown(c->fd, SHUT_RDWR);
                outbox_close(&c->out);
                continue;
            }
        }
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

Client *client_new(Lobby *L, int fd, int ws)
{
    Client *c = calloc(1, sizeof(*c));
    if (!c)
        return NULL;
    c->fd = fd;
    c->ws = ws; /* 要在 writer thread 啟動前設好 */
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

static void do_create(Lobby *L, Client *c, int vs_ai)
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
    r->ai_seat = -1;
    if (vs_ai) {
        r->ai_seat = 1;
        r->ready[1] = 1; /* bot 一直都是準備好的 */
        r->ai_seed = (unsigned)time(NULL) ^ (unsigned)c->id * 2246822519u;
        r->faction[1] = (Faction)(rand_r(&r->ai_seed) % FACTION_COUNT); /* bot 隨機挑一個陣營 */
    }

    pthread_mutex_lock(&L->mu);
    r->id = L->next_room_id++;
    r->next = L->rooms;
    L->rooms = r;
    c->room = r;
    c->seat = 0;
    pthread_mutex_unlock(&L->mu);

    LOG("%s 開了房間 %d%s", c->name, r->id, vs_ai ? "（對電腦）" : "");
    send_srv(c, &(SrvMsg){.type = SM_ROOM_JOINED, .room_id = r->id, .seat = 0});
    if (vs_ai) {
        SrvMsg pj = {.type = SM_PLAYER_JOINED};
        strcpy(pj.name, AI_NAME);
        send_srv(c, &pj);
    }
    for (int s = 0; s < NUM_SEATS; s++)
        send_srv(c, &(SrvMsg){.type = SM_FACTION, .seat = s, .faction = r->faction[s]});
    send_srv(c, &(SrvMsg){.type = SM_MODE, .mode = r->mode});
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
    int seat = !seat_taken(r, 0) ? 0 : !seat_taken(r, 1) ? 1 : -1;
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
    for (int s = 0; s < NUM_SEATS; s++)
        send_srv(c, &(SrvMsg){.type = SM_FACTION, .seat = s, .faction = r->faction[s]});
    send_srv(c, &(SrvMsg){.type = SM_MODE, .mode = r->mode});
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
    if (seat_taken(r, 0) && seat_taken(r, 1) && r->ready[0] && r->ready[1]) {
        r->dice_seed = (unsigned)time(NULL) ^ ((unsigned)r->id * 2654435761u);
        match_start(&r->match, &L->map, r->faction[0], r->faction[1], roll_rand_r, &r->dice_seed);
        r->match.g.mode = r->mode;
        r->state = ROOM_PLAYING;
        reset_turn_timer(L, r);
        for (int s = 0; s < NUM_SEATS; s++) {
            if (!r->seats[s])
                continue; /* bot 的席位 */
            send_snapshot(r->seats[s], &r->match.g);
            send_timer(L, r, r->seats[s]);
        }
        LOG("房間 %d 開戰：%s vs %s", r->id, r->seats[0] ? r->seats[0]->name : AI_NAME,
            r->seats[1] ? r->seats[1]->name : AI_NAME);
    }
    pthread_mutex_unlock(&r->mu);
}

/* 房間等待時選陣營；選了之後通知房裡的人 */
static void do_pick(Client *c, Faction f)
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
    r->faction[c->seat] = f;
    for (int s = 0; s < NUM_SEATS; s++)
        if (r->seats[s])
            send_srv(r->seats[s], &(SrvMsg){.type = SM_FACTION, .seat = c->seat, .faction = f});
    pthread_mutex_unlock(&r->mu);
    LOG("%s 選了 %s", c->name, FACTIONS[f].label);
}

static void do_pick_mode(Client *c, GameMode mode)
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
    r->mode = mode;
    for (int s = 0; s < NUM_SEATS; s++)
        if (r->seats[s])
            send_srv(r->seats[s], &(SrvMsg){.type = SM_MODE, .mode = mode});
    pthread_mutex_unlock(&r->mu);
    LOG("%s 選了%s模式", c->name, mode_label(mode));
}

static void do_sync(Lobby *L, Client *c)
{
    Room *r = c->room;
    if (!r) {
        client_send_err(c, E_BAD_STATE, "not_in_room");
        return;
    }
    pthread_mutex_lock(&r->mu);
    if (r->state == ROOM_WAITING) {
        client_send_err(c, E_BAD_STATE, "not_started");
    } else {
        send_snapshot(c, &r->match.g);
        send_timer(L, r, c);
    }
    pthread_mutex_unlock(&r->mu);
}

/* 廣播一批事件之後：對局結束就收尾，一次啟動結束就重設計時 */
static void after_events(Lobby *L, Room *r)
{
    if (r->match.g.over) {
        r->state = ROOM_OVER;
        r->turn_deadline_ms = 0;
        for (int s = 0; s < NUM_SEATS; s++)
            r->reserve[s].active = 0; /* 對局結束，保留的席位也沒用了 */
        LOG("房間 %d 結束，勝方席位 %d", r->id, r->match.g.winner_seat);
    } else if (r->match.g.active_unit == -1) {
        reset_turn_timer(L, r);
    }
}

static void do_game(Lobby *L, Client *c, const Cmd *cmd)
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
        after_events(L, r);
    }
    pthread_mutex_unlock(&r->mu);
}

/* 主動離開或斷線。reason 是 PLAYER_LEFT 的 leave / disconnect。
 * 對局中主動離開算投降；斷線則先保留席位 L->grace 秒等他重連（grace 為 0 就直接判負）。 */
static void leave_room(Lobby *L, Client *c, const char *reason, OverReason over)
{
    Room *r = c->room;
    if (!r)
        return;

    pthread_mutex_lock(&L->mu);
    pthread_mutex_lock(&r->mu);
    Client *other = r->seats[1 - c->seat];
    int keep = over == OVER_DISCONNECT && r->state == ROOM_PLAYING && L->grace > 0;

    EventList out = {.n = 0};
    if (keep) {
        Reservation *rv = &r->reserve[c->seat];
        rv->active = 1;
        rv->player_id = c->id;
        snprintf(rv->token, sizeof(rv->token), "%s", c->token);
        snprintf(rv->name, sizeof(rv->name), "%s", c->name);
        rv->deadline_ms = now_ms() + L->grace * 1000LL;
        if (other) {
            SrvMsg pd = {.type = SM_PLAYER_DISCONNECTED, .seconds = L->grace};
            strcpy(pd.name, c->name);
            send_srv(other, &pd);
        }
    } else {
        if (r->state == ROOM_PLAYING) {
            match_forfeit(&r->match, c->seat, over, &out);
        }
        if (other) {
            SrvMsg pl = {.type = SM_PLAYER_LEFT};
            strcpy(pl.name, c->name);
            snprintf(pl.reason, sizeof(pl.reason), "%s", reason);
            send_srv(other, &pl);
        }
    }
    r->seats[c->seat] = NULL;
    if (!keep) {
        r->ready[0] = r->ready[1] = 0;
        if (r->ai_seat >= 0)
            r->ready[r->ai_seat] = 1;
    }
    broadcast_events(r, &out); /* 這時只剩對手在房裡 */
    if (out.n > 0)
        after_events(L, r);

    int empty = room_empty(r);
    if (empty)
        unlink_room(L, r);
    int room_id = r->id; /* 放鎖之後 r 可能已經被對手釋放，不能再讀 */
    pthread_mutex_unlock(&r->mu);
    pthread_mutex_unlock(&L->mu);

    LOG("%s 離開房間 %d（%s%s）", c->name, room_id, reason, keep ? "，保留席位等重連" : "");
    c->room = NULL;
    c->seat = -1;
    if (empty) {
        /* 已經從列表拿掉、房裡也沒人，不會再有別的 thread 碰到它 */
        pthread_mutex_destroy(&r->mu);
        free(r);
    }
}

/* 斷線的玩家帶 id 和 token 回來：找到保留的席位就接回去，送快照讓他回到原本的局面 */
static void do_reconnect(Lobby *L, Client *c, const Cmd *cmd)
{
    pthread_mutex_lock(&L->mu);
    for (Room *r = L->rooms; r; r = r->next) {
        pthread_mutex_lock(&r->mu);
        for (int s = 0; s < NUM_SEATS; s++) {
            Client *old = r->seats[s];
            if (old && old->id == cmd->player_id && strcmp(old->token, cmd->token) == 0) {
                /* 舊連線還沒被判定斷線：把它踢掉，請新連線稍後再試（那時席位已經保留好了） */
                shutdown(old->fd, SHUT_RDWR);
                pthread_mutex_unlock(&r->mu);
                pthread_mutex_unlock(&L->mu);
                client_send_err(c, E_BAD_STATE, "retry");
                return;
            }
            Reservation *rv = &r->reserve[s];
            if (!rv->active || rv->player_id != cmd->player_id || strcmp(rv->token, cmd->token) != 0)
                continue;

            rv->active = 0;
            c->id = rv->player_id; /* 沿用原本的 id 和 token，之後還能再重連 */
            snprintf(c->token, sizeof(c->token), "%s", rv->token);
            snprintf(c->name, sizeof(c->name), "%s", rv->name);
            c->has_hello = 1;
            c->room = r;
            c->seat = s;
            r->seats[s] = c;

            SrvMsg w = {.type = SM_WELCOME, .player_id = c->id};
            strcpy(w.token, c->token);
            send_srv(c, &w);
            send_srv(c, &(SrvMsg){.type = SM_ROOM_JOINED, .room_id = r->id, .seat = s});
            Client *other = r->seats[1 - s];
            const char *other_name = other                       ? other->name
                                     : r->ai_seat == 1 - s       ? AI_NAME
                                     : r->reserve[1 - s].active ? r->reserve[1 - s].name
                                                                 : NULL;
            if (other_name) {
                SrvMsg pj = {.type = SM_PLAYER_JOINED};
                snprintf(pj.name, sizeof(pj.name), "%s", other_name);
                send_srv(c, &pj);
            }
            send_snapshot(c, &r->match.g);
            send_timer(L, r, c);
            if (other) {
                SrvMsg pb = {.type = SM_PLAYER_BACK};
                strcpy(pb.name, c->name);
                send_srv(other, &pb);
            }
            LOG("%s 重連回房間 %d（席位 %d）", c->name, r->id, s);
            pthread_mutex_unlock(&r->mu);
            pthread_mutex_unlock(&L->mu);
            return;
        }
        pthread_mutex_unlock(&r->mu);
    }
    pthread_mutex_unlock(&L->mu);
    client_send_err(c, E_NO_SUCH_ROOM, "no_session");
}

/* 等人加入的房間：還在等待、只有一個人、不是對電腦的房 */
static void list_rooms(Lobby *L, Client *c)
{
    SrvMsg m = {.type = SM_ROOMS};
    pthread_mutex_lock(&L->mu);
    for (Room *r = L->rooms; r && m.room_n < PROTO_MAX_ROOMS; r = r->next) {
        pthread_mutex_lock(&r->mu);
        if (r->state == ROOM_WAITING && r->ai_seat < 0) {
            Client *host = NULL;
            int n = 0;
            for (int k = 0; k < NUM_SEATS; k++)
                if (r->seats[k]) {
                    host = r->seats[k];
                    n++;
                }
            if (n == 1 && host != c) {
                m.room_ids[m.room_n] = r->id;
                strcpy(m.room_host[m.room_n], host->name);
                m.room_n++;
            }
        }
        pthread_mutex_unlock(&r->mu);
    }
    pthread_mutex_unlock(&L->mu);
    send_srv(c, &m);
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

    if (cmd.type == CMD_LIST_ROOMS) {
        list_rooms(L, c);
        return;
    }
    if (cmd.type == CMD_PING) {
        send_srv(c, &(SrvMsg){.type = SM_PONG});
        return;
    }

    if (!c->has_hello) {
        if (cmd.type == CMD_RECONNECT) {
            do_reconnect(L, c, &cmd);
            return;
        }
        if (cmd.type != CMD_HELLO) {
            client_send_err(c, E_BAD_STATE, "hello_first");
            return;
        }
        c->has_hello = 1;
        strcpy(c->name, cmd.name);
        make_token(c->token, c->id);
        LOG("玩家 %d 登記為 %s", c->id, c->name);
        SrvMsg w = {.type = SM_WELCOME, .player_id = c->id};
        strcpy(w.token, c->token);
        send_srv(c, &w);
        return;
    }

    switch (cmd.type) {
    case CMD_HELLO:
    case CMD_RECONNECT:
        client_send_err(c, E_BAD_STATE, "already_hello");
        break;
    case CMD_CREATE_ROOM:
        do_create(L, c, 0);
        break;
    case CMD_CREATE_AI_ROOM:
        do_create(L, c, 1);
        break;
    case CMD_JOIN_ROOM:
        do_join(L, c, cmd.room_id);
        break;
    case CMD_READY:
        do_ready(c, L);
        break;
    case CMD_PICK_FACTION:
        do_pick(c, (Faction)cmd.faction);
        break;
    case CMD_PICK_MODE:
        do_pick_mode(c, (GameMode)cmd.mode);
        break;
    case CMD_SYNC:
        do_sync(L, c);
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
    case CMD_SKILL:
    case CMD_END_ACTIVATION:
    case CMD_PASS:
        do_game(L, c, &cmd);
        break;
    case CMD_PING:
    case CMD_LIST_ROOMS:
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

/* 保留的席位過期：判負，跟原本的斷線一樣送 PLAYER_LEFT 再送 GAME_OVER。拿著房間鎖呼叫 */
static void expire_reservations(Lobby *L, Room *r, long long now)
{
    for (int s = 0; s < NUM_SEATS; s++) {
        Reservation *rv = &r->reserve[s];
        if (!rv->active || now < rv->deadline_ms)
            continue;
        rv->active = 0;
        LOG("%s 沒有在時限內重連，房間 %d 判負", rv->name, r->id);
        if (r->state != ROOM_PLAYING)
            continue;
        Client *other = r->seats[1 - s];
        if (other) {
            SrvMsg pl = {.type = SM_PLAYER_LEFT};
            strcpy(pl.name, rv->name);
            strcpy(pl.reason, "disconnect");
            send_srv(other, &pl);
        }
        EventList out;
        match_forfeit(&r->match, s, OVER_DISCONNECT, &out);
        broadcast_events(r, &out);
        after_events(L, r);
    }
}

/* 對電腦：輪到 bot 就下一步（每步間隔 ai_delay_ms；0 表示一路下到換人）。拿著房間鎖呼叫 */
static void ai_step(Lobby *L, Room *r, long long now)
{
    if (r->ai_seat < 0 || r->state != ROOM_PLAYING)
        return;
    for (int guard = 0; guard < 64; guard++) {
        GameState *g = &r->match.g;
        if (g->over || g->turn_seat != r->ai_seat || bot_waiting_for_server(g)) {
            r->ai_next_ms = 0;
            return;
        }
        if (r->ai_next_ms == 0)
            r->ai_next_ms = now + L->ai_delay_ms; /* 剛輪到 bot：先停一下 */
        if (now < r->ai_next_ms)
            return;
        Cmd c = bot_pick(g, &r->ai_seed);
        EventList out;
        if (match_command(&r->match, r->ai_seat, &c, &out) != OK) {
            /* 照理不會發生（bot 只挑合法的動作）；保險起見直接結束這次啟動 */
            match_timeout(&r->match, &out);
        }
        broadcast_events(r, &out);
        after_events(L, r);
        /* 攻擊之後多停一下，讓玩家看完擲骰動畫 */
        int attacked = out.n > 0 && (out.ev[0].type == EV_ATTACK || out.ev[0].type == EV_CHARGE);
        r->ai_next_ms = now + L->ai_delay_ms + (attacked && L->ai_delay_ms > 0 ? 1000 : 0);
        if (L->ai_delay_ms > 0)
            return;
    }
}

void lobby_tick(Lobby *L)
{
    long now = (long)time(NULL);
    long long ms = now_ms();
    pthread_mutex_lock(&L->mu);
    if (L->heartbeat_timeout > 0)
        for (Client *c = L->clients; c; c = c->next) {
            /* 網頁版的分頁切到背景時，瀏覽器會停掉畫面更新，client 自己的 PING 就送不出來。
             * 改由 server 送 WebSocket ping：瀏覽器在背景也會自動回 pong，reader 收到任何資料都算活著 */
            int open = atomic_load(&c->ws_open);
            if (c->ws && open && now - c->last_ping >= WS_PING_INTERVAL) {
                if (outbox_push(&c->out, "", 0) != 0)
                    shutdown(c->fd, SHUT_RDWR);
                c->last_ping = now;
            }
            /* 還在傳網頁檔案（或還沒握手）的連線不會送任何東西進來；資料檔有幾 MB，慢的網路要傳很久，給寬一點 */
            int limit = c->ws && !open ? WEB_FILE_TIMEOUT : L->heartbeat_timeout;
            if (now - atomic_load(&c->last_seen) > limit)
                shutdown(c->fd, SHUT_RDWR); /* reader 的 recv 會回傳 0，由它收尾 */
        }

    Room **pp = &L->rooms;
    while (*pp) {
        Room *r = *pp;
        pthread_mutex_lock(&r->mu);
        expire_reservations(L, r, ms);
        ai_step(L, r, ms);
        if (r->state == ROOM_PLAYING && r->turn_deadline_ms > 0 && ms >= r->turn_deadline_ms) {
            EventList out;
            match_timeout(&r->match, &out);
            LOG("房間 %d 回合逾時", r->id);
            broadcast_events(r, &out);
            after_events(L, r);
            if (r->state == ROOM_PLAYING && r->match.g.active_unit == -1)
                reset_turn_timer(L, r);
        }
        int empty = room_empty(r);
        pthread_mutex_unlock(&r->mu);
        if (empty) {
            /* 兩人都斷線而且都過期了：沒有人會再碰這間房 */
            *pp = r->next;
            pthread_mutex_destroy(&r->mu);
            free(r);
        } else {
            pp = &r->next;
        }
    }
    pthread_mutex_unlock(&L->mu);
}
