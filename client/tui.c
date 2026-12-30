/* tui.c — 文字模式介面：沒有 raylib 也能玩，也方便在終端機除錯 */
#include "tui.h"

#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define C_RESET "\033[0m"
#define C_SEAT0 "\033[1;34m"
#define C_SEAT1 "\033[1;31m"
#define C_DIM "\033[2m"
#define C_HI "\033[7m"

static int color = 1;

static const char *seat_color(int seat)
{
    if (!color)
        return "";
    return seat == 0 ? C_SEAT0 : C_SEAT1;
}


static void print_board(const Session *s)
{
    const GameState *g = &s->g;
    printf("\n第 %d 回合  比分 %d : %d  輪到席位 %d%s\n", g->round > MAX_ROUNDS ? MAX_ROUNDS : g->round,
           total_score(g, 0), total_score(g, 1), g->turn_seat, g->turn_seat == s->seat ? "（你）" : "");
    /* 每格 5 欄寬：代號是一個中文字（2 欄）加上兩位數的編號 */
    printf("    ");
    for (int x = 0; x < MAP_W; x++)
        printf(" %2d  ", x);
    printf("\n");
    for (int y = 0; y < MAP_H; y++) {
        printf(" %d  ", y);
        for (int x = 0; x < MAP_W; x++) {
            int who = unit_at(g, x, y);
            if (who >= 0) {
                const Unit *u = &g->units[who];
                const char *hi = (color && who == g->active_unit) ? C_HI : "";
                printf("%s%s%s%-2d%s%s", seat_color(u->owner_seat), hi, unit_glyph(u->type), who,
                       color ? C_RESET : "", u->st[ST_POISON] ? "*" : u->st[ST_MARK] ? "!" : " ");
                continue;
            }
            switch (g->map.tiles[y][x]) {
            case TILE_FOREST:   printf("%s  ^  %s", color ? "\033[32m" : "", color ? C_RESET : ""); break;
            case TILE_MOUNTAIN: printf("%s  M  %s", color ? "\033[33m" : "", color ? C_RESET : ""); break;
            case TILE_RIVER:    printf("%s  ~  %s", color ? "\033[36m" : "", color ? C_RESET : ""); break;
            default:            printf("%s  .  %s", color ? C_DIM : "", color ? C_RESET : ""); break;
            }
        }
        printf("\n");
    }
    printf("  地形：^ 森林 M 山地（掩體） ~ 河流  ! 被標記  * 中毒\n");
    for (int seat = 0; seat < NUM_SEATS; seat++) {
        printf("  席位 %d%s %s%s：", seat, seat == s->seat ? "（你）" : "", FACTIONS[g->faction[seat]].label,
               g->faction[seat] == FAC_GREENSKIN ? "" : "");
        for (int i = seat * UNITS_PER_SEAT; i < (seat + 1) * UNITS_PER_SEAT; i++) {
            const Unit *u = &g->units[i];
            if (!u->present)
                continue;
            if (!unit_alive(u))
                printf(" %s%d 陣亡", unit_glyph(u->type), i);
            else
                printf(" %s%s%d%s %s 血%d%s", seat_color(seat), unit_glyph(u->type), i, color ? C_RESET : "",
                       UNIT_STATS[u->type].label, u->hp, u->done ? "(已動)" : "");
        }
        printf("\n");
    }
    if (g->active_unit >= 0) {
        const Unit *u = &g->units[g->active_unit];
        printf("  啟動中：%d，還能走 %d，%s\n", g->active_unit, g->move_left, g->acted ? "已經做過動作" : "還可以做一個動作");
        for (int k = 0; k < SKILL_SLOTS; k++) {
            SkillId id = unit_skill(u, k);
            if (id == SK_NONE)
                continue;
            if (u->cd[k])
                printf("  技能 %d「%s」：冷卻中（%d 回合）\n", k + 1, SKILLS[id].label, u->cd[k]);
            else
                printf("  技能 %d「%s」：%s\n", k + 1, SKILLS[id].label, SKILLS[id].desc);
        }
    }
}

static void render(const Session *s)
{
    if (s->phase == PH_PLAYING || s->phase == PH_OVER || s->phase == PH_RECONNECTING) {
        print_board(s);
        for (int i = s->log_n - 1; i >= 0; i--)
            if (i < 3)
                printf("  · %s\n", s->log[i]);
    }
    int left = session_time_left(s);
    if (left >= 0)
        printf("[%s｜這次啟動剩 %d 秒] %s\n> ", session_phase_name(s->phase), left, s->status);
    else
        printf("[%s] %s\n> ", session_phase_name(s->phase), s->status);
    fflush(stdout);
}

static void help(void)
{
    printf("指令：\n"
           "  create             開房\n"
           "  ai                 對電腦\n"
           "  join <房號>         加入房間\n"
           "  ready              準備\n"
           "  a <隊員>            啟動隊員（例如 a 0）\n"
           "  m <x> <y>          移動（移動力可以拆成動作前後兩段；離開敵人身邊會被藉機攻擊）\n"
           "  s <目標>            射擊（射手）\n"
           "  f <目標>            近戰（目標要相鄰）\n"
           "  sk <1|2> <x> <y>   用第 1 或第 2 個技能，目標格 (x,y)（對自己的技能填自己的位置）\n"
           "  fac <1-4>          在房間裡選陣營：1 王國遊騎隊 2 矮人鐵衛 3 綠皮戰幫 4 腐沼教團\n"
           "  e                  結束這名隊員的行動\n"
           "  sync               重新同步\n"
           "  leave              離開房間（對局中算投降）\n"
           "  quit               結束程式\n");
}

static void handle_input(App *a, char *line)
{
    Session *s = &a->s;
    char cmd[16] = "";
    int p1, p2;
    if (sscanf(line, "%15s", cmd) != 1)
        return;
    if (!strcmp(cmd, "help") || !strcmp(cmd, "?"))
        help();
    else if (!strcmp(cmd, "create"))
        session_create_room(s);
    else if (!strcmp(cmd, "ai"))
        session_create_ai_room(s);
    else if (!strcmp(cmd, "join") && sscanf(line, "%*s %d", &p1) == 1)
        session_join_room(s, p1);
    else if (!strcmp(cmd, "ready"))
        session_ready(s);
    else if (!strcmp(cmd, "a") && sscanf(line, "%*s %d", &p1) == 1)
        session_activate(s, p1);
    else if (!strcmp(cmd, "m") && sscanf(line, "%*s %d %d", &p1, &p2) == 2)
        session_move(s, p1, p2);
    else if (!strcmp(cmd, "s") && sscanf(line, "%*s %d", &p1) == 1)
        session_shoot(s, p1);
    else if (!strcmp(cmd, "f") && sscanf(line, "%*s %d", &p1) == 1)
        session_melee(s, p1);
    else if (!strcmp(cmd, "sk")) {
        int slot, x, y;
        if (sscanf(line, "%*s %d %d %d", &slot, &x, &y) == 3 && slot >= 1 && slot <= SKILL_SLOTS)
            session_skill(s, slot - 1, x, y);
        else
            printf("用法：sk <1|2> <x> <y>\n");
    }
    else if (!strcmp(cmd, "fac") && sscanf(line, "%*s %d", &p1) == 1 && p1 >= 1 && p1 <= FACTION_COUNT)
        session_pick_faction(s, (Faction)(p1 - 1));
    else if (!strcmp(cmd, "e"))
        session_end(s);
    else if (!strcmp(cmd, "sync"))
        session_sync(s);
    else if (!strcmp(cmd, "leave"))
        session_leave(s);
    else if (!strcmp(cmd, "quit"))
        a->quit = 1;
    else
        printf("看不懂，輸入 help 看指令\n");
    s->changed = 1;
}

int tui_run(App *a)
{
    color = isatty(STDOUT_FILENO);
    if (isatty(STDIN_FILENO))
        printf("輸入 help 看指令\n");
    int stdin_open = 1;
    char buf[256];
    size_t len = 0;

    while (!a->quit) {
        struct pollfd p = {.fd = STDIN_FILENO, .events = POLLIN};
        int r = poll(&p, stdin_open ? 1 : 0, 30);
        if (r > 0) {
            ssize_t n = read(STDIN_FILENO, buf + len, sizeof(buf) - 1 - len);
            if (n <= 0) {
                /* Ctrl+D（或導向的檔案讀完）。bot 模式繼續跑讓它下完；
                 * 否則先送 LEAVE 讓 server 立刻知道（對局中算投降），不要只靠斷線偵測 */
                stdin_open = 0;
                if (!a->bot) {
                    Phase p = a->s.phase;
                    if (p == PH_ROOM || p == PH_PLAYING || p == PH_OVER) {
                        session_leave(&a->s);
                        printf("\n收到 Ctrl+D：%s，結束程式\n", p == PH_PLAYING ? "已投降" : "已離開房間");
                    } else {
                        printf("\n收到 Ctrl+D，結束程式\n");
                    }
                    a->quit = 1;
                }
            } else {
                len += (size_t)n;
                buf[len] = '\0';
                char *nl;
                while ((nl = strchr(buf, '\n'))) {
                    *nl = '\0';
                    handle_input(a, buf);
                    memmove(buf, nl + 1, strlen(nl + 1) + 1);
                    len = strlen(buf);
                }
                if (len >= sizeof(buf) - 1)
                    len = 0;
            }
        }
        app_pump(a);
        if (a->s.changed) {
            render(&a->s);
            a->s.changed = 0;
        }
    }
    printf("\n");
    return a->s.phase == PH_CLOSED ? 1 : 0;
}
