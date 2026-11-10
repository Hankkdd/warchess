/* spawn.h — 整合測試用：在背景啟動 bin/server，等它開始 listen */
#ifndef SPAWN_H
#define SPAWN_H

#include <sys/types.h>

/* 回傳 server 的 pid，port 寫進 *port；log 寫到 log_path。失敗直接結束程式。
 * heartbeat、turn_limit、grace 對應 server 的 -t、-T、-g（秒）；網頁 port 是 *port + 1 */
pid_t spawn_server(int heartbeat, int turn_limit, int grace, const char *log_path, int *port);
/* 結束 server；回傳 1 表示它在測試過程中一直活著 */
int stop_server(pid_t pid);

#endif
