#include "game.h"

#include <stdio.h>
#include <string.h>

const char *err_name(ErrCode e)
{
    static const char *names[] = {
        "OK", "PARSE", "BAD_STATE", "NOT_YOUR_TURN", "NO_AP", "OUT_OF_RANGE",
        "BLOCKED", "BAD_TARGET", "ALREADY_DONE", "NO_SUCH_ROOM", "ROOM_FULL",
    };
    if ((unsigned)e >= sizeof(names) / sizeof(names[0]))
        return "UNKNOWN";
    return names[e];
}

int map_load(Map *m, int id, const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f)
        return -1;

    memset(m, 0, sizeof(*m));
    m->id = id;

    char line[256];
    int y = 0;
    while (y < MAP_H && fgets(line, sizeof(line), f)) {
        if (line[0] == ';' || line[0] == '\n') /* 註解或空行 */
            continue;
        if (strlen(line) < MAP_W) {
            fclose(f);
            return -1;
        }
        for (int x = 0; x < MAP_W; x++) {
            switch (line[x]) {
            case '.': m->tiles[y][x] = TILE_PLAIN; break;
            case '#': m->tiles[y][x] = TILE_BLOCKED; break;
            default: fclose(f); return -1;
            }
        }
        y++;
    }
    fclose(f);
    return y == MAP_H ? 0 : -1;
}

void game_init(GameState *g, const Map *m)
{
    memset(g, 0, sizeof(*g));
    g->map = *m;
    g->round = 1;
    g->turn_seat = 0;
    g->active_unit = -1;
    /* TODO(B)：出生點、兵種、血量 */
    for (int i = 0; i < NUM_UNITS; i++) {
        g->units[i].id = i;
        g->units[i].owner_seat = i / UNITS_PER_SEAT;
    }
}

void apply_event(GameState *g, const Event *ev)
{
    /* TODO(B)：依 ev->type 更新狀態 */
    g->last_seq = ev->seq;
}
