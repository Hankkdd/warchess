/* conn_web.c — 網頁版的連線層：跟 conn.c 同一組介面，改用瀏覽器的 WebSocket
 *
 * 瀏覽器不能開 TCP socket，也沒有我們用的那種 thread；收訊息是事件回呼，
 * 在每一幀之間由瀏覽器呼叫，所以佇列不用加鎖。收到的資料一樣交給 LineBuf 拆行。
 */
#include "conn.h"

#include <emscripten/websocket.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void push_line(Conn *c, const char *line)
{
    LineNode *n = malloc(sizeof(*n));
    if (!n)
        return;
    n->next = NULL;
    snprintf(n->line, sizeof(n->line), "%s", line);
    if (c->tail)
        c->tail->next = n;
    else
        c->head = n;
    c->tail = n;
}

static EM_BOOL on_open(int type, const EmscriptenWebSocketOpenEvent *e, void *ud)
{
    (void)type;
    (void)e;
    Conn *c = ud;
    c->open = 1;
    if (c->pending) { /* 連上之前就送的（例如 HELLO）現在補送 */
        emscripten_websocket_send_utf8_text(c->ws, c->pending);
        free(c->pending);
        c->pending = NULL;
        c->pending_len = 0;
    }
    return EM_TRUE;
}

static EM_BOOL on_message(int type, const EmscriptenWebSocketMessageEvent *e, void *ud)
{
    (void)type;
    Conn *c = ud;
    uint32_t n = e->numBytes;
    if (e->isText && n > 0 && e->data[n - 1] == '\0')
        n--; /* Emscripten 給文字訊息時，長度包含結尾的 '\0'，不能放進拆行緩衝區 */
    if (linebuf_push(&c->lb, (const char *)e->data, n) != 0) {
        c->closed = 1;
        return EM_TRUE;
    }
    char line[PROTO_MAX_LINE];
    int r;
    while ((r = linebuf_pop(&c->lb, line, sizeof(line))) == 1)
        push_line(c, line);
    if (r < 0)
        c->closed = 1;
    return EM_TRUE;
}

static EM_BOOL on_close(int type, const EmscriptenWebSocketCloseEvent *e, void *ud)
{
    (void)type;
    (void)e;
    ((Conn *)ud)->closed = 1;
    return EM_TRUE;
}

static EM_BOOL on_error(int type, const EmscriptenWebSocketErrorEvent *e, void *ud)
{
    (void)type;
    (void)e;
    ((Conn *)ud)->closed = 1;
    return EM_TRUE;
}

/* host 以 "ws" 開頭就當作完整網址（例如 ws://主機:9528/ws），不然組成 ws://host:port/ws */
int conn_open(Conn *c, const char *host, int port)
{
    memset(c, 0, sizeof(*c));
    linebuf_init(&c->lb);
    char url[256];
    if (strncmp(host, "ws", 2) == 0)
        snprintf(url, sizeof(url), "%s", host);
    else
        snprintf(url, sizeof(url), "ws://%s:%d/ws", host, port);

    EmscriptenWebSocketCreateAttributes attr;
    emscripten_websocket_init_create_attributes(&attr);
    attr.url = url;
    EMSCRIPTEN_WEBSOCKET_T ws = emscripten_websocket_new(&attr);
    if (ws <= 0)
        return -1;
    c->ws = ws;
    emscripten_websocket_set_onopen_callback(ws, c, on_open);
    emscripten_websocket_set_onmessage_callback(ws, c, on_message);
    emscripten_websocket_set_onclose_callback(ws, c, on_close);
    emscripten_websocket_set_onerror_callback(ws, c, on_error);
    return 0; /* 連線是非同步的：連不上會在之後觸發 on_close，conn_poll 回傳 -1 */
}

int conn_send(Conn *c, const char *line, int len)
{
    if (c->closed)
        return -1;
    if (!c->open) {
        char *p = realloc(c->pending, c->pending_len + (size_t)len + 1);
        if (!p)
            return -1;
        memcpy(p + c->pending_len, line, (size_t)len);
        c->pending_len += (size_t)len;
        p[c->pending_len] = '\0';
        c->pending = p;
        return 0;
    }
    char buf[PROTO_MAX_LINE + 1];
    if (len > PROTO_MAX_LINE)
        return -1;
    memcpy(buf, line, (size_t)len);
    buf[len] = '\0';
    return emscripten_websocket_send_utf8_text(c->ws, buf) == EMSCRIPTEN_RESULT_SUCCESS ? 0 : -1;
}

int conn_poll(Conn *c, char *out)
{
    LineNode *n = c->head;
    if (!n)
        return c->closed ? -1 : 0;
    c->head = n->next;
    if (!c->head)
        c->tail = NULL;
    memcpy(out, n->line, PROTO_MAX_LINE);
    free(n);
    return 1;
}

void conn_abort(Conn *c)
{
    c->closed = 1;
}

void conn_close(Conn *c)
{
    if (c->ws > 0) {
        emscripten_websocket_close(c->ws, 1000, "bye");
        emscripten_websocket_delete(c->ws); /* 也會拿掉回呼，之後不會再碰到 c */
        c->ws = 0;
    }
    LineNode *n = c->head;
    while (n) {
        LineNode *next = n->next;
        free(n);
        n = next;
    }
    c->head = c->tail = NULL;
    free(c->pending);
    c->pending = NULL;
}
