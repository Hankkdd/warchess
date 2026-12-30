#include "ws.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

/* ---- SHA-1（FIPS 180-1）---- */

static uint32_t rol(uint32_t v, int n)
{
    return (v << n) | (v >> (32 - n));
}

static void sha1_block(uint32_t h[5], const uint8_t *p)
{
    uint32_t w[80];
    for (int i = 0; i < 16; i++)
        w[i] = (uint32_t)p[i * 4] << 24 | (uint32_t)p[i * 4 + 1] << 16 | (uint32_t)p[i * 4 + 2] << 8 | p[i * 4 + 3];
    for (int i = 16; i < 80; i++)
        w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
    for (int i = 0; i < 80; i++) {
        uint32_t f, k;
        if (i < 20) {
            f = (b & c) | (~b & d);
            k = 0x5A827999;
        } else if (i < 40) {
            f = b ^ c ^ d;
            k = 0x6ED9EBA1;
        } else if (i < 60) {
            f = (b & c) | (b & d) | (c & d);
            k = 0x8F1BBCDC;
        } else {
            f = b ^ c ^ d;
            k = 0xCA62C1D6;
        }
        uint32_t t = rol(a, 5) + f + e + k + w[i];
        e = d;
        d = c;
        c = rol(b, 30);
        b = a;
        a = t;
    }
    h[0] += a;
    h[1] += b;
    h[2] += c;
    h[3] += d;
    h[4] += e;
}

void sha1(const uint8_t *data, size_t len, uint8_t out[20])
{
    uint32_t h[5] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
    size_t i = 0;
    for (; i + 64 <= len; i += 64)
        sha1_block(h, data + i);

    /* 補位：0x80、補 0、最後 8 bytes 是位元長度 */
    uint8_t tail[128] = {0};
    size_t rest = len - i;
    memcpy(tail, data + i, rest);
    tail[rest] = 0x80;
    size_t tail_len = rest + 1 + 8 <= 64 ? 64 : 128;
    uint64_t bits = (uint64_t)len * 8;
    for (int k = 0; k < 8; k++)
        tail[tail_len - 1 - k] = (uint8_t)(bits >> (8 * k));
    for (size_t k = 0; k < tail_len; k += 64)
        sha1_block(h, tail + k);

    for (int k = 0; k < 5; k++) {
        out[k * 4] = (uint8_t)(h[k] >> 24);
        out[k * 4 + 1] = (uint8_t)(h[k] >> 16);
        out[k * 4 + 2] = (uint8_t)(h[k] >> 8);
        out[k * 4 + 3] = (uint8_t)h[k];
    }
}

size_t base64_encode(const uint8_t *in, size_t len, char *out)
{
    static const char tbl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t o = 0;
    for (size_t i = 0; i < len; i += 3) {
        uint32_t v = (uint32_t)in[i] << 16;
        if (i + 1 < len)
            v |= (uint32_t)in[i + 1] << 8;
        if (i + 2 < len)
            v |= in[i + 2];
        out[o++] = tbl[(v >> 18) & 63];
        out[o++] = tbl[(v >> 12) & 63];
        out[o++] = i + 1 < len ? tbl[(v >> 6) & 63] : '=';
        out[o++] = i + 2 < len ? tbl[v & 63] : '=';
    }
    out[o] = '\0';
    return o;
}

void ws_accept_key(const char *client_key, char *out)
{
    char buf[128];
    snprintf(buf, sizeof(buf), "%s258EAFA5-E914-47DA-95CA-C5AB0DC85B11", client_key); /* RFC 6455 規定的 GUID */
    uint8_t digest[20];
    sha1((const uint8_t *)buf, strlen(buf), digest);
    base64_encode(digest, 20, out);
}

/* ---- frame ---- */

int ws_frame_header(uint8_t *hdr, size_t n)
{
    hdr[0] = 0x81; /* FIN + 文字 frame */
    if (n < 126) {
        hdr[1] = (uint8_t)n;
        return 2;
    }
    if (n <= 0xFFFF) {
        hdr[1] = 126;
        hdr[2] = (uint8_t)(n >> 8);
        hdr[3] = (uint8_t)n;
        return 4;
    }
    hdr[1] = 127;
    for (int i = 0; i < 8; i++)
        hdr[2 + i] = (uint8_t)((uint64_t)n >> (56 - 8 * i));
    return 10;
}

void ws_decoder_init(WsDecoder *d)
{
    d->len = 0;
}

WsResult ws_decode(WsDecoder *d, const uint8_t *in, size_t n, void (*on_data)(void *ctx, const char *p, size_t len),
                   void *ctx)
{
    if (d->len + n > sizeof(d->buf))
        return WS_ERROR;
    memcpy(d->buf + d->len, in, n);
    d->len += n;

    for (;;) {
        if (d->len < 2)
            return WS_OK;
        uint8_t *b = d->buf;
        int opcode = b[0] & 0x0F;
        int masked = b[1] & 0x80;
        uint64_t plen = b[1] & 0x7F;
        size_t pos = 2;
        if (plen == 126) {
            if (d->len < 4)
                return WS_OK;
            plen = (uint64_t)b[2] << 8 | b[3];
            pos = 4;
        } else if (plen == 127) {
            if (d->len < 10)
                return WS_OK;
            plen = 0;
            for (int i = 0; i < 8; i++)
                plen = plen << 8 | b[2 + i];
            pos = 10;
        }
        if (!masked || plen > WS_BUF_MAX - 14)
            return WS_ERROR; /* client 送的一定要有遮罩；我們的訊息都很短 */
        if (d->len < pos + 4 + plen)
            return WS_OK; /* 還沒收完整個 frame */

        uint8_t *mask = b + pos;
        uint8_t *payload = b + pos + 4;
        for (uint64_t i = 0; i < plen; i++)
            payload[i] ^= mask[i % 4];

        switch (opcode) {
        case 0x0: /* 延續 */
        case 0x1: /* 文字 */
        case 0x2: /* 二進位 */
            on_data(ctx, (const char *)payload, (size_t)plen);
            break;
        case 0x8: /* close */
            return WS_CLOSE;
        default: /* ping / pong：pong 是回應 server 的 ping，reader 收到資料時已經更新活動時間，這裡不用處理 */
            break;
        }

        size_t used = pos + 4 + (size_t)plen;
        memmove(d->buf, d->buf + used, d->len - used);
        d->len -= used;
    }
}

/* ---- HTTP ---- */

int http_parse(const char *req, HttpRequest *out)
{
    memset(out, 0, sizeof(*out));
    if (sscanf(req, "GET %127s HTTP/1.", out->path) != 1)
        return -1;
    const char *line = strstr(req, "\r\n");
    while (line && line[2] != '\r') {
        line += 2;
        const char *colon = strchr(line, ':');
        const char *end = strstr(line, "\r\n");
        if (!colon || !end || colon > end)
            break;
        size_t name_len = (size_t)(colon - line);
        const char *v = colon + 1;
        while (*v == ' ')
            v++;
        size_t vlen = (size_t)(end - v);
        if (name_len == 7 && strncasecmp(line, "Upgrade", 7) == 0 && vlen >= 9 && strncasecmp(v, "websocket", 9) == 0)
            out->upgrade = 1;
        if (name_len == 17 && strncasecmp(line, "Sec-WebSocket-Key", 17) == 0 && vlen < sizeof(out->key)) {
            memcpy(out->key, v, vlen);
            out->key[vlen] = '\0';
        }
        line = end;
    }
    return 0;
}
