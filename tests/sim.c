/* sim.c — 平衡模擬：四個陣營兩兩對打（bot 對 bot），印出勝率表
 *
 * 用法：./bin/sim [每個組合幾場，預設 1000] [陣營代號：只跑有這個陣營的組合，例如 KINGDOM]
 * 每個組合一半場次 A 坐席位 0（先手）、一半 B 坐席位 0，抵銷先手優勢。
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bot.h"
#include "game.h"
#include "match.h"

typedef struct {
    int games, wins_a, wins_b, draws, wipeouts, rounds_total;
    int score_a, score_b;
} Result;

static int skill_use[UNIT_TYPE_COUNT];

static int play(const Map *map, Faction f0, Faction f1, unsigned seed, int *wiped, int *rounds, int score[2])
{
    unsigned dice = seed * 2654435761u + 7, agent = seed * 40503u + 11;
    Match m;
    match_start(&m, map, f0, f1, roll_rand_r, &dice);
    for (int step = 0; step < 5000 && !m.g.over; step++) {
        Cmd c = bot_pick(&m.g, &agent);
        EventList out;
        if (match_command(&m, m.g.turn_seat, &c, &out) != OK) {
            fprintf(stderr, "bot 送了不合法的指令（%s vs %s，seed %u，第 %d 步，指令 %d）\n", FACTIONS[f0].name,
                    FACTIONS[f1].name, seed, step, c.type);
            exit(1);
        }
        for (int i = 0; i < out.n; i++)
            if (out.ev[i].type == EV_SKILL || out.ev[i].type == EV_AIM || out.ev[i].type == EV_MARK ||
                out.ev[i].type == EV_HEAL || out.ev[i].type == EV_CHARGE)
                skill_use[m.g.units[out.ev[i].unit].type]++;
    }
    if (!m.g.over) {
        fprintf(stderr, "對局沒有結束（seed %u）\n", seed);
        exit(1);
    }
    *wiped = seat_wiped_out(&m.g, 0) || seat_wiped_out(&m.g, 1);
    *rounds = m.g.round > MAX_ROUNDS ? MAX_ROUNDS : m.g.round;
    score[0] = total_score(&m.g, 0);
    score[1] = total_score(&m.g, 1);
    return m.g.winner_seat;
}

int main(int argc, char *argv[])
{
    int n = argc > 1 ? atoi(argv[1]) : 1000;
    int only = argc > 2 ? faction_from_name(argv[2]) : -1;
    Map map;
    if (map_load(&map, 1, "maps/map01.txt") != 0) {
        fprintf(stderr, "讀不到 maps/map01.txt，要在專案根目錄執行\n");
        return 1;
    }

    Result r[FACTION_COUNT][FACTION_COUNT];
    memset(r, 0, sizeof(r));
    int seat0_wins = 0, total = 0;
    for (int a = 0; a < FACTION_COUNT; a++)
        for (int b = a; b < FACTION_COUNT; b++) {
            if (only >= 0 && a != only && b != only)
                continue;
            Result *res = &r[a][b];
            for (int i = 0; i < n; i++) {
                int a_first = i % 2 == 0;
                Faction f0 = a_first ? a : b, f1 = a_first ? b : a;
                int wiped, rounds, sc[2];
                int w = play(&map, f0, f1, (unsigned)(a * 100000 + b * 10000 + i + 1), &wiped, &rounds, sc);
                res->games++;
                res->wipeouts += wiped;
                res->rounds_total += rounds;
                res->score_a += a_first ? sc[0] : sc[1];
                res->score_b += a_first ? sc[1] : sc[0];
                if (w < 0)
                    res->draws++;
                else if ((w == 0) == a_first)
                    res->wins_a++;
                else
                    res->wins_b++;
                seat0_wins += w == 0;
                total++;
            }
        }

    printf("每個組合 %d 場（雙方輪流先手）；勝率是「列」對「欄」的勝率，平手另計\n\n", n);
    printf("%-12s", "");
    for (int b = 0; b < FACTION_COUNT; b++)
        printf("%-14s", FACTIONS[b].label);
    printf("\n");
    for (int a = 0; a < FACTION_COUNT; a++) {
        printf("%-12s", FACTIONS[a].label);
        for (int b = 0; b < FACTION_COUNT; b++) {
            const Result *res = a <= b ? &r[a][b] : &r[b][a];
            int wins = a <= b ? res->wins_a : res->wins_b;
            if (a == b)
                printf("%-12s", "—");
            else
                printf("%5.1f%%       ", 100.0 * wins / res->games);
        }
        printf("\n");
    }
    printf("\n組合細節：\n");
    for (int a = 0; a < FACTION_COUNT; a++)
        for (int b = a + 1; b < FACTION_COUNT; b++) {
            const Result *res = &r[a][b];
            if (res->games == 0)
                continue; /* 只跑某個陣營時，其他組合沒有跑 */
            printf("  %s vs %s：%d／%d／平手 %d，平均分 %.2f : %.2f，全滅結束 %.0f%%，平均 %.1f 回合\n",
                   FACTIONS[a].label, FACTIONS[b].label, res->wins_a, res->wins_b, res->draws,
                   (double)res->score_a / res->games, (double)res->score_b / res->games,
                   100.0 * res->wipeouts / res->games, (double)res->rounds_total / res->games);
        }
    printf("\n先手（席位 0）勝率：%.1f%%\n", 100.0 * seat0_wins / total);
    printf("\n技能使用次數（全部場次）：\n");
    for (int t = 0; t < UNIT_TYPE_COUNT; t++)
        if (UNIT_STATS[t].skill != SK_NONE)
            printf("  %-8s %d\n", UNIT_STATS[t].label, skill_use[t]);
    return 0;
}
