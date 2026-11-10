/* outbox.h — 每個連線的待送佇列
 *
 * 規則：拿著大廳鎖或房間鎖時不寫 socket，只把訊息放進對方的佇列；
 * 每個連線有自己的 writer thread 把佇列裡的訊息送出去。
 * 對方網路卡住時只會卡住他自己的 writer，不會拖住整間房。
 */
#ifndef OUTBOX_H
#define OUTBOX_H

#include <pthread.h>
#include <stddef.h>

#define OUTBOX_MAX 256 /* 堆積超過這麼多則就當作對方卡死，斷線處理 */

typedef struct OutMsg {
    struct OutMsg *next;
    size_t len;
    char data[];
} OutMsg;

typedef struct {
    pthread_mutex_t mu;
    pthread_cond_t cv;
    OutMsg *head, *tail;
    int count;
    int closed;
} Outbox;

void outbox_init(Outbox *ob);
/* 放入一則訊息；佇列已關閉或已滿回傳 -1 */
int outbox_push(Outbox *ob, const char *data, size_t len);
/* 取出一則（呼叫的人負責 free）；沒有訊息就等，關閉且清空後回傳 NULL */
OutMsg *outbox_pop(Outbox *ob);
/* 不再接受新訊息；writer 把剩下的送完就結束 */
void outbox_close(Outbox *ob);
void outbox_destroy(Outbox *ob);

#endif
