#include "conn.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static void push_line(Conn *c, const char *line)
{
    LineNode *n = malloc(sizeof(*n));
    if (!n)
        return;
    n->next = NULL;
    snprintf(n->line, sizeof(n->line), "%s", line);
    pthread_mutex_lock(&c->mu);
    if (c->tail)
        c->tail->next = n;
    else
        c->head = n;
    c->tail = n;
    pthread_mutex_unlock(&c->mu);
}

static void *net_main(void *arg)
{
    Conn *c = arg;
    LineBuf lb;
    linebuf_init(&lb);
    char chunk[PROTO_MAX_LINE], line[PROTO_MAX_LINE];
    for (;;) {
        ssize_t n = recv(c->fd, chunk, sizeof(chunk), 0);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0 || linebuf_push(&lb, chunk, (size_t)n) != 0)
            break;
        int r;
        while ((r = linebuf_pop(&lb, line, sizeof(line))) == 1)
            push_line(c, line);
        if (r < 0)
            break;
    }
    pthread_mutex_lock(&c->mu);
    c->closed = 1;
    pthread_mutex_unlock(&c->mu);
    return NULL;
}

int conn_open(Conn *c, const char *host, int port)
{
    memset(c, 0, sizeof(*c));
    c->fd = -1;

    char ps[16];
    snprintf(ps, sizeof(ps), "%d", port);
    struct addrinfo hints = {0}, *res;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, ps, &hints, &res) != 0)
        return -1;

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0 || connect(fd, res->ai_addr, res->ai_addrlen) != 0) {
        if (fd >= 0)
            close(fd);
        freeaddrinfo(res);
        return -1;
    }
    freeaddrinfo(res);

    int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    c->fd = fd;
    pthread_mutex_init(&c->mu, NULL);
    if (pthread_create(&c->thread, NULL, net_main, c) != 0) {
        close(fd);
        return -1;
    }
    return 0;
}

int conn_send(Conn *c, const char *line, int len)
{
    int off = 0;
    while (off < len) {
        ssize_t k = send(c->fd, line + off, (size_t)(len - off), MSG_NOSIGNAL);
        if (k < 0 && errno == EINTR)
            continue;
        if (k <= 0)
            return -1;
        off += (int)k;
    }
    return 0;
}

int conn_poll(Conn *c, char *out)
{
    pthread_mutex_lock(&c->mu);
    LineNode *n = c->head;
    if (n) {
        c->head = n->next;
        if (!c->head)
            c->tail = NULL;
    }
    int closed = c->closed;
    pthread_mutex_unlock(&c->mu);

    if (!n)
        return closed ? -1 : 0;
    memcpy(out, n->line, PROTO_MAX_LINE);
    free(n);
    return 1;
}

void conn_abort(Conn *c)
{
    if (c->fd >= 0)
        shutdown(c->fd, SHUT_RDWR); /* 網路 thread 的 recv 會回來，之後 conn_poll 回傳 -1 */
}

void conn_close(Conn *c)
{
    if (c->fd < 0)
        return;
    shutdown(c->fd, SHUT_RDWR); /* 讓網路 thread 的 recv 回來 */
    pthread_join(c->thread, NULL);
    close(c->fd);
    c->fd = -1;
    LineNode *n = c->head;
    while (n) {
        LineNode *next = n->next;
        free(n);
        n = next;
    }
    c->head = c->tail = NULL;
    pthread_mutex_destroy(&c->mu);
}
