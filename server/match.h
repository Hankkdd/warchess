/* match.h — server 的對局狀態機（B 負責）
 *
 * 不碰網路也不碰鎖：呼叫的人（連線層）要先拿房間鎖，再把產生的事件送給兩個玩家。
 * 每則事件在這裡配發 seq，並且已經用 apply_event 套用到 m->g，
 * 所以 server 手上的狀態和 client 套用同一串事件後的狀態一定相同。
 */
#ifndef MATCH_H
#define MATCH_H

#include "game.h"
#include "protocol.h"

/* 擲一顆 sides 面骰，回傳 1..sides。測試時換成固定的點數。 */
typedef int (*RollFn)(void *ctx, int sides);

/* 一個指令最多產生：動作本身 + 回合結算 + 對局結束 */
#define MATCH_MAX_EVENTS 4

typedef struct {
    Event ev[MATCH_MAX_EVENTS];
    int n;
} EventList;

typedef struct {
    GameState g;
    uint32_t next_seq;
    RollFn roll;
    void *roll_ctx;
} Match;

void match_start(Match *m, const Map *map, Faction f0, Faction f1, RollFn roll, void *roll_ctx);

/* 處理對局指令（ACTIVATE、MOVE、SHOOT、MELEE、CHARGE、AIM、HEAL、MARK、SKILL、END_ACTIVATION、PASS）。
 * 不合法就回傳錯誤代碼、狀態不變、out->n == 0；合法就回傳 OK，out 是要廣播的事件。 */
ErrCode match_command(Match *m, int seat, const Cmd *c, EventList *out);

/* 回合逾時：結束目前這次啟動（見 timeout_unit）；反擊的機會逾時就當作放棄 */
void match_timeout(Match *m, EventList *out);

/* 投降或斷線：loser_seat 判負 */
void match_forfeit(Match *m, int loser_seat, OverReason reason, EventList *out);

/* 預設的擲骰：ctx 指向一個 unsigned int 種子，用 rand_r，不同房間互不干擾 */
int roll_rand_r(void *ctx, int sides);

#endif
