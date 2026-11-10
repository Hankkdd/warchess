#include "protocol.h"

#include <string.h>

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
