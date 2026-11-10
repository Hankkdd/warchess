/* bot.h — 測試用的隨機但合法的玩家 */
#ifndef BOT_H
#define BOT_H

#include "game.h"
#include "protocol.h"

/* 輪到 g->turn_seat 時要送的指令：能射就射，不能射就往最近的敵人走，走不了就結束 */
Cmd bot_pick(const GameState *g, unsigned *seed);

/* 照本地狀態看，server 是不是還有事件沒送來（回合結算、對局結束） */
int bot_waiting_for_server(const GameState *g);

#endif
