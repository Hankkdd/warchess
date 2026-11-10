/* client — C 負責
 *
 * 用法：./bin/client [host] [port]
 * TODO(C)：網路 thread + 事件佇列、本地 GameState、送出前驗證、raylib 畫面
 * 只有主迴圈會改 GameState，網路 thread 只把收到的行放進佇列。
 */
#include <stdio.h>
#include <stdlib.h>

#include "game.h"
#include "protocol.h"

#ifdef USE_RAYLIB
#include <raylib.h>
#endif

int main(int argc, char *argv[])
{
    const char *host = argc > 1 ? argv[1] : "127.0.0.1";
    int port = argc > 2 ? atoi(argv[2]) : 9527;

#ifdef USE_RAYLIB
    printf("client 骨架（raylib）：連到 %s:%d\n", host, port);
#else
    printf("client 骨架（沒有 raylib）：連到 %s:%d\n", host, port);
#endif
    return 0;
}
