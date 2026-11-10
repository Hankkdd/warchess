/* 規則模組與協定工具的單元測試，不需要網路。make test 執行。 */
#include <stdio.h>
#include <string.h>

#include "game.h"
#include "protocol.h"

static int failures = 0;

#define CHECK(cond)                                                      \
    do {                                                                 \
        if (!(cond)) {                                                   \
            fprintf(stderr, "%s:%d: CHECK 失敗：%s\n", __FILE__, __LINE__, #cond); \
            failures++;                                                  \
        }                                                                \
    } while (0)

static void test_map_load(void)
{
    Map m;
    CHECK(map_load(&m, 1, "maps/map01.txt") == 0);
    CHECK(m.id == 1);
}

static void test_game_init(void)
{
    Map m;
    map_load(&m, 1, "maps/map01.txt");
    GameState g;
    game_init(&g, &m);
    CHECK(g.round == 1);
    CHECK(g.active_unit == -1);
    CHECK(g.units[3].owner_seat == 0);
    CHECK(g.units[4].owner_seat == 1);
}

/* 半行、一次兩行都要能正確拆出來 */
static void test_linebuf(void)
{
    LineBuf lb;
    char line[PROTO_MAX_LINE];
    linebuf_init(&lb);

    linebuf_push(&lb, "HELLO Al", 8);
    CHECK(linebuf_pop(&lb, line, sizeof(line)) == 0);

    linebuf_push(&lb, "ice\nREADY\r\n", 11);
    CHECK(linebuf_pop(&lb, line, sizeof(line)) == 1);
    CHECK(strcmp(line, "HELLO Alice") == 0);
    CHECK(linebuf_pop(&lb, line, sizeof(line)) == 1);
    CHECK(strcmp(line, "READY") == 0);
    CHECK(linebuf_pop(&lb, line, sizeof(line)) == 0);
}

static void test_split(void)
{
    char line[] = "MOVE 1 2 3";
    char *argv[PROTO_MAX_ARGS];
    int argc = proto_split(line, argv, PROTO_MAX_ARGS);
    CHECK(argc == 4);
    CHECK(strcmp(argv[0], "MOVE") == 0);
    CHECK(strcmp(argv[3], "3") == 0);
}

int main(void)
{
    test_map_load();
    test_game_init();
    test_linebuf();
    test_split();

    if (failures) {
        fprintf(stderr, "%d 個檢查失敗\n", failures);
        return 1;
    }
    printf("全部通過\n");
    return 0;
}
