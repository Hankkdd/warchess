/* main_web.c — 網頁版進入點（Emscripten）
 *
 * 網頁由 server 的網頁 port 提供（http://主機:9528/），所以直接連回同一個主機的 /ws。
 * 暱稱從網址的 ?name= 拿；沒有就跳出對話框問。瀏覽器不能跑 while 迴圈，
 * 改用 emscripten_set_main_loop 讓瀏覽器每一幀呼叫一次 gui_frame。
 */
#include <ctype.h>
#include <emscripten.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "app.h"
#include "game.h"
#include "gui.h"

static App app;
static Map map;

static void frame(void)
{
    gui_frame(&app); /* 網頁不會「結束程式」，關分頁就好 */
}

/* 只留英數字、最多 15 字；空的就給一個隨機名字 */
static void clean_name(const char *in, char *out)
{
    size_t k = 0;
    for (; *in && k < PROTO_MAX_NAME - 1; in++)
        if (isalnum((unsigned char)*in))
            out[k++] = *in;
    out[k] = '\0';
    if (k == 0)
        snprintf(out, PROTO_MAX_NAME, "Player%d", (int)(time(NULL) % 1000));
}

int main(void)
{
    if (map_load(&map, 1, "maps/map01.txt") != 0) {
        printf("讀不到地圖檔\n");
        return 1;
    }

    char name[PROTO_MAX_NAME];
    const char *q = emscripten_run_script_string(
        "(new URLSearchParams(location.search).get('name')) || (prompt('暱稱（英數字，最多 15 字）', '') || '')");
    clean_name(q, name);

    char url[256];
    snprintf(url, sizeof(url), "%s",
             emscripten_run_script_string("(location.protocol === 'https:' ? 'wss://' : 'ws://') + location.host + '/ws'"));

    app.bot_delay_ms = 300;
    app.bot_seed = (unsigned)time(NULL);
    if (gui_init(NULL, NULL) != 0)
        return 1;
    app_connect(&app, &map, name, url, 0);
    emscripten_set_main_loop(frame, 0, 1);
    return 0;
}
