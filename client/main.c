/* client 進入點
 *
 * 用法：./bin/client [選項] [host] [port]
 *   -n 名字     暱稱（英數字，預設 Player）
 *   -c          進大廳就自動開房
 *   -A          進大廳就自動開一間對電腦的房
 *   -F 陣營     進房就選這個陣營（KINGDOM、DWARF、GREENSKIN、PLAGUE）
 *   -j 房號     進大廳就自動加入這間房
 *   -r          對手進房就自動按準備
 *   -b          bot 自動下（隱含 -r）
 *   -d 毫秒     bot 每步之間的間隔（預設 300）
 *   -x          對局結束就結束程式
 *   -t          強制文字模式（有編 raylib 時預設開圖形視窗）
 *   -s 檔名     圖形模式：開戰後截一張圖存檔再結束（測試用）
 *   -f 字型檔   圖形模式：含中文的 .ttf（預設自動找）
 */
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "app.h"
#include "game.h"
#include "tui.h"

#ifdef USE_RAYLIB
#include "gui.h"
#endif

static void usage(const char *prog)
{
    fprintf(stderr, "用法：%s [-n 名字] [-c | -j 房號] [-r] [-b] [-d 毫秒] [-x] [-t] [-s 截圖檔] [-f 字型] [host] [port]\n",
            prog);
}

int main(int argc, char *argv[])
{
    App app = {0};
    app.auto_faction = -1;
    app.bot_delay_ms = 300;
    app.bot_seed = (unsigned)time(NULL) ^ (unsigned)getpid();
    const char *name = "Player";
    const char *shot_path = NULL;
    const char *font_path = NULL;
    int text = 0;

    int opt;
    while ((opt = getopt(argc, argv, "n:cAj:rbd:xts:f:F:")) != -1) {
        switch (opt) {
        case 'n': name = optarg; break;
        case 'c': app.auto_create = 1; break;
        case 'A': app.auto_ai = 1; app.auto_ready = 1; break;
        case 'j': app.auto_join = atoi(optarg); break;
        case 'r': app.auto_ready = 1; break;
        case 'b': app.bot = 1; app.auto_ready = 1; break;
        case 'd': app.bot_delay_ms = atoi(optarg); break;
        case 'x': app.quit_on_over = 1; break;
        case 't': text = 1; break;
        case 's': shot_path = optarg; break;
        case 'f': font_path = optarg; break;
        case 'F':
            if ((app.auto_faction = faction_from_name(optarg)) < 0) {
                fprintf(stderr, "沒有這個陣營：%s\n", optarg);
                return 2;
            }
            break;
        default: usage(argv[0]); return 2;
        }
    }
    const char *host = optind < argc ? argv[optind] : "127.0.0.1";
    int port = optind + 1 < argc ? atoi(argv[optind + 1]) : 9527;

    if (!valid_name(name)) {
        fprintf(stderr, "暱稱只能用英數字、1–15 字\n");
        return 2;
    }

    Map map;
    if (map_load(&map, 1, "maps/map01.txt") != 0) {
        fprintf(stderr, "無法載入 maps/map01.txt（要在專案根目錄執行）\n");
        return 1;
    }

    signal(SIGPIPE, SIG_IGN);
    if (app_connect(&app, &map, name, host, port) != 0) {
        fprintf(stderr, "%s\n", app.s.status);
        return 1;
    }

    int rc;
#ifdef USE_RAYLIB
    if (!text)
        rc = gui_run(&app, shot_path, font_path);
    else
        rc = tui_run(&app);
#else
    (void)text;
    (void)shot_path;
    (void)font_path;
    rc = tui_run(&app);
#endif

    app_close(&app);
    return rc;
}
