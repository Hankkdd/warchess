/* protocol.h — 文字協定的解析與組裝
 *
 * 草稿：11/11 定稿。一行一則、以 '\n' 結尾、最長 PROTO_MAX_LINE bytes，
 * 格式為「類型 參數1 參數2 …」，空白分隔。
 */
#ifndef PROTOCOL_H
#define PROTOCOL_H

#include <stddef.h>

#include "game.h"

#define PROTO_MAX_LINE 512
#define PROTO_MAX_ARGS 16

/* TCP 是位元組串流：recv() 可能只收到半行或一次多行，先放進這個緩衝區再一行一行取 */
typedef struct {
    char buf[PROTO_MAX_LINE * 2];
    size_t len;
} LineBuf;

void linebuf_init(LineBuf *lb);
/* 放入新收到的資料；超過容量回傳 -1 */
int linebuf_push(LineBuf *lb, const char *data, size_t n);
/* 取出一行（不含 '\n'）放到 out；沒有完整的一行回傳 0，取到回傳 1，該行太長回傳 -1 */
int linebuf_pop(LineBuf *lb, char *out, size_t outsz);

/* 把一行切成 argv（會改寫 line）；回傳參數個數 */
int proto_split(char *line, char *argv[], int max);

/* TODO(11/11)：每種訊息的 parse_* / fmt_* 函式 */

#endif
