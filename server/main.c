/* server — A 負責連線與大廳，B 負責對局狀態機與擲骰
 *
 * 用法：./bin/server [port]
 * TODO(A)：accept 迴圈、每連線一個 thread、大廳與房間、心跳逾時、待送佇列
 */
#include <stdio.h>
#include <stdlib.h>

#include "game.h"
#include "protocol.h"

#define DEFAULT_PORT 9527

int main(int argc, char *argv[])
{
    int port = argc > 1 ? atoi(argv[1]) : DEFAULT_PORT;

    Map map;
    if (map_load(&map, 1, "maps/map01.txt") != 0) {
        fprintf(stderr, "無法載入 maps/map01.txt（要在專案根目錄執行）\n");
        return 1;
    }

    printf("server 骨架：port %d，地圖 %d 已載入\n", port, map.id);
    return 0;
}
