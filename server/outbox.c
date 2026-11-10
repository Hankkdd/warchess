#include "outbox.h"

#include <stdlib.h>
#include <string.h>

void outbox_init(Outbox *ob)
{
    pthread_mutex_init(&ob->mu, NULL);
    pthread_cond_init(&ob->cv, NULL);
    ob->head = ob->tail = NULL;
    ob->count = 0;
    ob->closed = 0;
}

int outbox_push(Outbox *ob, const char *data, size_t len)
{
    OutMsg *m = malloc(sizeof(OutMsg) + len);
    if (!m)
        return -1;
    m->next = NULL;
    m->len = len;
    memcpy(m->data, data, len);

    pthread_mutex_lock(&ob->mu);
    if (ob->closed || ob->count >= OUTBOX_MAX) {
        pthread_mutex_unlock(&ob->mu);
        free(m);
        return -1;
    }
    if (ob->tail)
        ob->tail->next = m;
    else
        ob->head = m;
    ob->tail = m;
    ob->count++;
    pthread_cond_signal(&ob->cv);
    pthread_mutex_unlock(&ob->mu);
    return 0;
}

OutMsg *outbox_pop(Outbox *ob)
{
    pthread_mutex_lock(&ob->mu);
    while (!ob->head && !ob->closed)
        pthread_cond_wait(&ob->cv, &ob->mu);
    OutMsg *m = ob->head;
    if (m) {
        ob->head = m->next;
        if (!ob->head)
            ob->tail = NULL;
        ob->count--;
    }
    pthread_mutex_unlock(&ob->mu);
    return m;
}

void outbox_close(Outbox *ob)
{
    pthread_mutex_lock(&ob->mu);
    ob->closed = 1;
    pthread_cond_broadcast(&ob->cv);
    pthread_mutex_unlock(&ob->mu);
}

void outbox_destroy(Outbox *ob)
{
    OutMsg *m = ob->head;
    while (m) {
        OutMsg *next = m->next;
        free(m);
        m = next;
    }
    pthread_mutex_destroy(&ob->mu);
    pthread_cond_destroy(&ob->cv);
}
