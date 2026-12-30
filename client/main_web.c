/* main_web.c — 網頁版進入點（Emscripten）
 *
 * 網頁由 server 的網頁 port 提供（http://主機:9528/），所以直接連回同一個主機的 /ws。
 * 暱稱從網址的 ?name= 拿；沒有就跳出對話框問。其他網址參數（跟原生版的命令列選項一樣）：
 *   ?faction=DWARF 進房就選這個陣營、?ai=1 自動開一間對電腦的房、?create=1 自動開房、?join=房號 自動加入、?ready=1 自動準備、?bot=1 交給 bot 下、?delay=毫秒
 * 瀏覽器不能跑 while 迴圈，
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

static int url_int(const char *key, int def)
{
    char js[160];
    snprintf(js, sizeof(js), "new URLSearchParams(location.search).get('%s') || ''", key);
    const char *v = emscripten_run_script_string(js);
    return *v ? atoi(v) : def;
}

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

    app.auto_faction =
        faction_from_name(emscripten_run_script_string("(new URLSearchParams(location.search).get('faction') || '').toUpperCase()"));
    app.auto_ai = url_int("ai", 0);
    app.auto_create = url_int("create", 0);
    app.auto_join = url_int("join", 0);
    app.auto_ready = url_int("ready", 0);
    app.bot = url_int("bot", 0);
    if (app.bot || app.auto_ai)
        app.auto_ready = 1;
    app.bot_delay_ms = url_int("delay", 300);
    app.bot_seed = (unsigned)time(NULL);
    gui_set_gallery(url_int("gallery", 0));
    if (gui_init(NULL, NULL) != 0)
        return 1;
    app_connect(&app, &map, name, url, 0);
    emscripten_set_main_loop(frame, 0, 1);
    return 0;
}
