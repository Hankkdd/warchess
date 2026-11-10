/* ws.h — WebSocket（RFC 6455）需要的最小功能，給網頁版 client 用
 *
 * 瀏覽器不能開 TCP socket，只能用 WebSocket。這裡只做 server 端需要的部分：
 *   - 握手：從 Sec-WebSocket-Key 算出 Sec-WebSocket-Accept（SHA-1 + base64，自己寫）
 *   - 收：解析 client 送來的 frame（一定有遮罩），把文字資料接起來交給原本的拆行邏輯
 *   - 送：每一則訊息包成一個文字 frame（server 送的不加遮罩）
 * 協定內容跟 TCP 版一模一樣，只是外面多包一層 frame。
 */
#ifndef WS_H
#define WS_H

#include <stddef.h>
#include <stdint.h>

void sha1(const uint8_t *data, size_t len, uint8_t out[20]);
/* 回傳寫入的長度（不含結尾 0） */
size_t base64_encode(const uint8_t *in, size_t len, char *out);
/* 從 client 的 key 算出回應用的 accept 值，out 至少 32 bytes */
void ws_accept_key(const char *client_key, char *out);

/* 文字 frame 的表頭；回傳表頭長度（2、4 或 10） */
int ws_frame_header(uint8_t *hdr, size_t payload_len);

/* 收到的 frame 一段一段餵進來，解出來的資料交給 on_data */
#define WS_BUF_MAX 8192
typedef struct {
    uint8_t buf[WS_BUF_MAX];
    size_t len;
} WsDecoder;

typedef enum {
    WS_OK = 0,
    WS_CLOSE, /* client 送了 close frame */
    WS_ERROR, /* 格式錯誤或 frame 太大 */
} WsResult;

void ws_decoder_init(WsDecoder *d);
WsResult ws_decode(WsDecoder *d, const uint8_t *in, size_t n, void (*on_data)(void *ctx, const char *p, size_t len),
                   void *ctx);

/* 解析 HTTP 請求（只看我們需要的）：路徑、是不是 WebSocket 升級、Sec-WebSocket-Key。
 * req 要以 "\r\n\r\n" 結束；格式不對回傳 -1 */
typedef struct {
    char path[128];
    int upgrade;
    char key[64];
} HttpRequest;

int http_parse(const char *req, HttpRequest *out);

#endif
