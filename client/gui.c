/* gui.c — raylib 平面畫面與滑鼠操作（只用 raylib 畫圖，不用它的網路功能）
 *
 * 操作：
 *   大廳：按「開房間」，或輸入房號後按「加入」
 *   房間：按「準備」
 *   對局：點自己的隊員啟動 → 點綠色格子移動、點紅框敵人射擊；E 或「結束行動」結束
 *   對局結束：按「回大廳」
 */
#include "gui.h"

#include <raylib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TILE 72
#define BOARD_X 20
#define BOARD_Y 64
#define PANEL_X (BOARD_X + MAP_W * TILE + 24)
#define WIN_W (PANEL_X + 380)
#define WIN_H (BOARD_Y + MAP_H * TILE + 110)

static const Color BG = {24, 26, 32, 255};
static const Color TILE_COLOR[TILE_TYPE_COUNT] = {
    [TILE_PLAIN] = {214, 206, 180, 255},
    [TILE_FOREST] = {104, 150, 90, 255},
    [TILE_MOUNTAIN] = {150, 130, 110, 255},
    [TILE_RIVER] = {80, 140, 200, 255},
};
static const Color SEAT_COLOR[NUM_SEATS] = {{52, 120, 220, 255}, {214, 64, 64, 255}};
static const Color MOVE_HINT = {80, 200, 120, 150};
static const Color SHOOT_HINT = {255, 70, 70, 255};
static const Color HEAL_HINT = {90, 230, 120, 255};
static const Color MARK_HINT = {255, 210, 60, 255};
static const Color TEXT = {235, 235, 235, 255};
static const Color DIM = {150, 150, 160, 255};

/* ---- 字型 ----
 * 中文字型（例如 DroidSansFallbackFull）常常沒有英數字，所以用兩個字型：
 * 英數字與符號用西文字型，其他（中文、全形標點）用中文字型，畫字時逐字挑。
 * raylib 只會畫載入時指定的字，所以中文字型採「用到才載入」：畫字前先記下沒看過的字，
 * 這一幀結束後如果有新字就重新載入。第一次出現的字只會缺一幀。 */

#define MAX_GLYPHS 4096
#define FONT_PX 40 /* 載入時的大小，畫的時候再縮放 */
static Font cjk, latin;
static int cjk_ok = 0, latin_ok = 0;
static int glyphs[MAX_GLYPHS];
static int glyph_n = 0;
static int glyph_dirty = 0;
static char cjk_file[512];

static int is_latin(int cp)
{
    return cp < 0x2E80; /* CJK 部首與之後的區段才交給中文字型 */
}

static void note_glyphs(const char *s)
{
    int n = 0;
    int *cps = LoadCodepoints(s, &n);
    for (int i = 0; i < n; i++) {
        if (is_latin(cps[i]))
            continue;
        int found = 0;
        for (int j = 0; j < glyph_n && !found; j++)
            found = glyphs[j] == cps[i];
        if (!found && glyph_n < MAX_GLYPHS) {
            glyphs[glyph_n++] = cps[i];
            glyph_dirty = 1;
        }
    }
    UnloadCodepoints(cps);
}

static void reload_font(void)
{
    if (!glyph_dirty || !cjk_file[0])
        return;
    if (cjk_ok)
        UnloadFont(cjk);
    cjk = LoadFontEx(cjk_file, FONT_PX, glyphs, glyph_n);
    SetTextureFilter(cjk.texture, TEXTURE_FILTER_BILINEAR);
    cjk_ok = cjk.glyphCount > 0;
    glyph_dirty = 0;
}

/* 逐字畫（draw = 0 時只量寬度），回傳總寬度 */
static float run_text(const char *s, float x, float y, float size, Color c, int draw)
{
    note_glyphs(s);
    int n = 0;
    int *cps = LoadCodepoints(s, &n);
    float pen = 0;
    for (int i = 0; i < n; i++) {
        int cp = cps[i];
        Font *f = is_latin(cp) ? (latin_ok ? &latin : NULL) : (cjk_ok ? &cjk : NULL);
        if (!f)
            f = latin_ok ? &latin : cjk_ok ? &cjk : NULL;
        if (!f) { /* 兩個字型都沒有：退回 raylib 內建字型（只有 ASCII） */
            char one[2] = {(char)(cp < 128 ? cp : '?'), 0};
            if (draw)
                DrawText(one, (int)(x + pen), (int)y, (int)size, c);
            pen += (float)MeasureText(one, (int)size) + 1;
            continue;
        }
        float scale = size / (float)f->baseSize;
        /* 還沒載入的字 raylib 會拿別的字代替，這一幀先空著，下一幀重新載入後就對了 */
        int loaded = f->glyphs[GetGlyphIndex(*f, cp)].value == cp;
        if (draw && cp != ' ' && loaded)
            DrawTextCodepoint(*f, cp, (Vector2){x + pen, y}, size, c);
        if (!loaded) {
            pen += size * 0.9f + 1;
            continue;
        }
        GlyphInfo gi = GetGlyphInfo(*f, cp);
        float adv = gi.advanceX ? (float)gi.advanceX : GetGlyphAtlasRec(*f, cp).width;
        pen += adv * scale + 1;
    }
    UnloadCodepoints(cps);
    return pen;
}

static void text(const char *s, float x, float y, float size, Color c)
{
    run_text(s, x, y, size, c, 1);
}

static float text_w(const char *s, float size)
{
    return run_text(s, 0, 0, size, WHITE, 0);
}

static const char *first_existing(const char *const *list, size_t n)
{
    for (size_t i = 0; i < n; i++)
        if (list[i] && FileExists(list[i]))
            return list[i];
    return NULL;
}

static void load_fonts(const char *want_cjk)
{
    const char *cjk_list[] = {
        want_cjk,
        "assets/font_cjk.ttf",
        "/usr/share/fonts/truetype/droid/DroidSansFallbackFull.ttf",
        "/usr/share/fonts/truetype/noto/NotoSansTC-Regular.ttf",
        "/mnt/c/Windows/Fonts/kaiu.ttf", /* WSL：Windows 的標楷體 */
    };
    const char *latin_list[] = {
        "assets/font_latin.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
        "/mnt/c/Windows/Fonts/arial.ttf",
    };
    const char *c = first_existing(cjk_list, sizeof(cjk_list) / sizeof(cjk_list[0]));
    const char *l = first_existing(latin_list, sizeof(latin_list) / sizeof(latin_list[0]));

    if (c)
        snprintf(cjk_file, sizeof(cjk_file), "%s", c);
    else
        fprintf(stderr, "找不到中文字型，中文會顯示成問號；用 -f 指定一個 .ttf\n");

    if (l) {
        int cps[128], k = 0;
        for (int i = 32; i < 127; i++)
            cps[k++] = i;
        cps[k++] = 0xB7;   /* · */
        cps[k++] = 0x2026; /* … */
        latin = LoadFontEx(l, FONT_PX, cps, k);
        SetTextureFilter(latin.texture, TEXTURE_FILTER_BILINEAR);
        latin_ok = latin.glyphCount > 0;
    }
}

/* ---- 小元件 ---- */

static int button(const char *label, Rectangle r, int enabled)
{
    Vector2 m = GetMousePosition();
    int hover = enabled && CheckCollisionPointRec(m, r);
    Color bg = !enabled ? (Color){60, 62, 70, 255} : hover ? (Color){90, 140, 230, 255} : (Color){64, 100, 180, 255};
    DrawRectangleRounded(r, 0.25f, 6, bg);
    float w = text_w(label, 22);
    text(label, r.x + (r.width - w) / 2, r.y + (r.height - 22) / 2, 22, enabled ? TEXT : DIM);
    return hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
}

static Rectangle tile_rect(int x, int y)
{
    return (Rectangle){(float)(BOARD_X + x * TILE), (float)(BOARD_Y + y * TILE), TILE, TILE};
}

static const char TYPE_CHAR[UNIT_TYPE_COUNT] = {'A', 'S', 'M', 'R'};
static const char *SKILL_NAME[UNIT_TYPE_COUNT] = {"衝鋒", "瞄準", "治療", "標記"};

/* ---- 動作模式：先選要做什麼，再點目標 ---- */

typedef enum {
    MODE_MOVE = 0,
    MODE_SHOOT,
    MODE_MELEE,
    MODE_SKILL,
} ActMode;

static ActMode mode = MODE_MOVE;
static int mode_unit = -1; /* 換人啟動時把模式重設成移動 */

/* 命中機率（百分比），已算進優勢劣勢 */
static int hit_chance(const GameState *g, int a, int t, AttackKind kind)
{
    int need = attack_need(g, a, t, kind);
    float p = (float)(DICE_SIDES - need + 1) / DICE_SIDES;
    int m = attack_mode(g, a, t, kind);
    if (m > 0)
        p = 1 - (1 - p) * (1 - p);
    else if (m < 0)
        p = p * p;
    return (int)(p * 100 + 0.5f);
}

/* 這一格在目前模式下能不能點，以及要畫什麼顏色的框；回傳 0 表示不能點 */
static int target_hint(Session *s, int who, Color *col, int *chance)
{
    GameState *g = &s->g;
    int me = s->seat, act = g->active_unit;
    *chance = -1;
    if (!session_can_act(s) || who < 0)
        return 0;
    switch (mode) {
    case MODE_SHOOT:
        if (validate_shoot(g, me, act, who) != OK)
            return 0;
        *col = SHOOT_HINT;
        *chance = hit_chance(g, act, who, ATK_SHOOT);
        return 1;
    case MODE_MELEE:
        if (validate_melee(g, me, act, who) != OK)
            return 0;
        *col = SHOOT_HINT;
        *chance = hit_chance(g, act, who, ATK_MELEE);
        return 1;
    case MODE_SKILL:
        switch (g->units[act].type) {
        case UNIT_ASSAULT: {
            int x, y;
            if (!session_charge_spot(s, who, &x, &y))
                return 0;
            *col = (Color){255, 140, 40, 255};
            *chance = hit_chance(g, act, who, ATK_MELEE);
            return 1;
        }
        case UNIT_MEDIC:
            *col = HEAL_HINT;
            return validate_heal(g, me, act, who) == OK;
        case UNIT_SCOUT:
            *col = MARK_HINT;
            return validate_mark(g, me, act, who) == OK;
        default:
            return 0;
        }
    default:
        return 0;
    }
}

/* ---- 畫面 ---- */

static void draw_tile(const GameState *g, int x, int y)
{
    Rectangle r = tile_rect(x, y);
    Tile t = g->map.tiles[y][x];
    Color c = TILE_COLOR[t];
    if (t == TILE_PLAIN && (x + y) % 2)
        c = ColorBrightness(c, -0.05f);
    DrawRectangleRec(r, c);
    float cx = r.x + TILE / 2.0f, cy = r.y + TILE / 2.0f;
    if (t == TILE_FOREST) { /* 三棵小樹 */
        for (int k = 0; k < 3; k++) {
            float tx = r.x + 14 + k * 22, ty = r.y + (k == 1 ? 18 : 30);
            DrawTriangle((Vector2){tx, ty}, (Vector2){tx - 9, ty + 18}, (Vector2){tx + 9, ty + 18},
                         (Color){50, 100, 50, 255});
        }
    } else if (t == TILE_MOUNTAIN) {
        DrawTriangle((Vector2){cx - 6, r.y + 12}, (Vector2){r.x + 8, r.y + TILE - 12},
                     (Vector2){r.x + TILE - 16, r.y + TILE - 12}, (Color){110, 95, 80, 255});
        DrawTriangle((Vector2){cx + 14, r.y + 26}, (Vector2){cx - 4, r.y + TILE - 12},
                     (Vector2){r.x + TILE - 6, r.y + TILE - 12}, (Color){125, 108, 92, 255});
    } else if (t == TILE_RIVER) {
        for (int k = 0; k < 3; k++)
            DrawLineEx((Vector2){r.x + 10, cy - 14 + k * 14}, (Vector2){r.x + TILE - 10, cy - 10 + k * 14}, 2,
                       (Color){170, 210, 240, 200});
    }
}

static void draw_objectives(const GameState *g)
{
    for (int i = 0; i < g->map.obj_n; i++) {
        Rectangle r = tile_rect(g->map.obj_x[i], g->map.obj_y[i]);
        Vector2 c = {r.x + TILE / 2.0f, r.y + TILE / 2.0f};
        int owner = objective_owner(g, i);
        Color ring = owner >= 0 ? SEAT_COLOR[owner] : (Color){90, 90, 90, 255};
        /* 菱形 */
        Vector2 top = {c.x, c.y - 26}, left = {c.x - 26, c.y}, bottom = {c.x, c.y + 26}, right = {c.x + 26, c.y};
        DrawTriangle(top, left, right, (Color){250, 240, 200, 255});
        DrawTriangle(left, bottom, right, (Color){250, 240, 200, 255});
        DrawLineEx(top, left, 4, ring);
        DrawLineEx(left, bottom, 4, ring);
        DrawLineEx(bottom, right, 4, ring);
        DrawLineEx(right, top, 4, ring);
    }
}

static void draw_board(Session *s, int flash)
{
    GameState *g = &s->g;
    int me = s->seat;
    int act = session_can_act(s) ? g->active_unit : -1;

    for (int y = 0; y < MAP_H; y++)
        for (int x = 0; x < MAP_W; x++) {
            draw_tile(g, x, y);
            if (act >= 0 && mode == MODE_MOVE && validate_move(g, me, act, x, y) == OK)
                DrawRectangleRec(tile_rect(x, y), MOVE_HINT);
        }
    for (int i = 0; i <= MAP_W; i++)
        DrawLine(BOARD_X + i * TILE, BOARD_Y, BOARD_X + i * TILE, BOARD_Y + MAP_H * TILE, (Color){0, 0, 0, 50});
    for (int i = 0; i <= MAP_H; i++)
        DrawLine(BOARD_X, BOARD_Y + i * TILE, BOARD_X + MAP_W * TILE, BOARD_Y + i * TILE, (Color){0, 0, 0, 50});
    draw_objectives(g);

    for (int i = 0; i < NUM_UNITS; i++) {
        Unit *u = &g->units[i];
        if (!unit_alive(u))
            continue;
        Rectangle r = tile_rect(u->x, u->y);
        Vector2 c = {r.x + TILE / 2.0f, r.y + TILE / 2.0f - 4};
        Color col = SEAT_COLOR[u->owner_seat];
        if (u->done)
            col = ColorBrightness(col, -0.45f);
        if (i == s->last_shot_target && flash)
            col = WHITE;

        if (i == g->active_unit)
            DrawCircleV(c, 29, (Color){255, 220, 80, 255});
        DrawCircleV(c, 24, col);
        if (u->owner_seat == me)
            DrawCircleLinesV(c, 24, WHITE);
        char label[8];
        snprintf(label, sizeof(label), "%c%d", TYPE_CHAR[u->type], i);
        float w = text_w(label, 20);
        text(label, c.x - w / 2, c.y - 10, 20, WHITE);
        if (u->marked) /* 被標記：右上角的準星 */
            DrawCircleLinesV((Vector2){r.x + TILE - 12, r.y + 12}, 7, MARK_HINT);

        int max = UNIT_STATS[u->type].max_hp;
        Rectangle bar = {r.x + 8, r.y + TILE - 10, TILE - 16, 5};
        DrawRectangleRec(bar, (Color){40, 40, 40, 200});
        bar.width = (TILE - 16) * (float)u->hp / (float)max;
        DrawRectangleRec(bar, u->hp * 3 > max ? (Color){90, 220, 90, 255} : (Color){240, 170, 40, 255});

        Color hc;
        int chance;
        if (target_hint(s, i, &hc, &chance)) {
            DrawRectangleLinesEx((Rectangle){r.x + 2, r.y + 2, TILE - 4, TILE - 4}, 4, hc);
            if (chance >= 0) {
                char pct[16];
                snprintf(pct, sizeof(pct), "%d%%", chance);
                text(pct, r.x + 5, r.y + 3, 16, hc);
            }
        }
    }
}

static void draw_top_bar(Session *s)
{
    char buf[160];
    GameState *g = &s->g;
    if (s->phase == PH_PLAYING || s->phase == PH_OVER) {
        snprintf(buf, sizeof(buf), "第 %d / %d 回合    比分  %d : %d", g->round > MAX_ROUNDS ? MAX_ROUNDS : g->round,
                 MAX_ROUNDS, g->score[0], g->score[1]);
        text(buf, BOARD_X, 18, 26, TEXT);
        const char *turn = s->phase == PH_OVER ? "對局結束" : session_my_turn(s) ? "輪到你" : "對手行動中";
        Color tc = s->phase == PH_OVER ? DIM : session_my_turn(s) ? (Color){120, 230, 140, 255} : DIM;
        float w = text_w(turn, 26);
        text(turn, BOARD_X + MAP_W * TILE - w, 18, 26, tc);
    } else {
        text("戰棋", BOARD_X, 14, 34, TEXT);
    }
}

static void draw_panel(Session *s)
{
    float x = PANEL_X, y = BOARD_Y;
    char buf[128];
    GameState *g = &s->g;

    snprintf(buf, sizeof(buf), "%s  [%s]", s->name, session_phase_name(s->phase));
    text(buf, x, y, 22, TEXT);
    y += 30;
    if (s->room_id > 0) {
        snprintf(buf, sizeof(buf), "房間 %d · 席位 %d（%s）· 對手 %s", s->room_id, s->seat, s->seat == 0 ? "藍" : "紅",
                 s->opponent[0] ? s->opponent : "（等待中）");
        text(buf, x, y, 18, DIM);
        y += 30;
    }

    if (s->phase == PH_PLAYING || s->phase == PH_OVER) {
        for (int seat = 0; seat < NUM_SEATS; seat++) {
            for (int i = seat * UNITS_PER_SEAT; i < (seat + 1) * UNITS_PER_SEAT; i++) {
                Unit *u = &g->units[i];
                const UnitStats *st = &UNIT_STATS[u->type];
                if (unit_alive(u))
                    snprintf(buf, sizeof(buf), "%c%d %s  血 %d/%d  移 %d 射 %d%s%s", TYPE_CHAR[u->type], i, st->label,
                             u->hp, st->max_hp, st->move, st->range, u->marked ? "  被標記" : "",
                             u->done ? "  已動" : "");
                else
                    snprintf(buf, sizeof(buf), "%c%d %s  陣亡", TYPE_CHAR[u->type], i, st->label);
                DrawRectangle((int)x, (int)y + 4, 10, 10, SEAT_COLOR[seat]);
                text(buf, x + 16, y, 17, unit_alive(u) ? TEXT : DIM);
                y += 21;
            }
            y += 6;
        }
        if (g->active_unit >= 0) {
            snprintf(buf, sizeof(buf), "啟動中：%c%d %s，剩 %d 點%s", TYPE_CHAR[g->units[g->active_unit].type],
                     g->active_unit, UNIT_STATS[g->units[g->active_unit].type].label, g->ap,
                     g->aimed ? "，已瞄準" : "");
            text(buf, x, y, 19, (Color){255, 220, 80, 255});
        }
        y += 28;
        for (int i = 0; i < s->log_n && i < 6; i++) {
            text(s->log[i], x, y, 16, i == 0 ? TEXT : DIM);
            y += 20;
        }
    }

    /* 狀態列 */
    text(s->status, BOARD_X, WIN_H - 28, 20, (Color){250, 210, 120, 255});
}

/* ---- 各階段的操作 ---- */

static char room_input[8] = "";

static void lobby_ui(Session *s)
{
    float cx = BOARD_X + MAP_W * TILE / 2.0f;
    text("1v1 線上小隊戰術", cx - text_w("1v1 線上小隊戰術", 28) / 2, BOARD_Y + 60, 28, TEXT);
    if (button("開房間", (Rectangle){cx - 120, BOARD_Y + 140, 240, 52}, s->phase == PH_LOBBY))
        session_create_room(s);

    /* 房號輸入 */
    int key;
    while ((key = GetCharPressed()) > 0)
        if (key >= '0' && key <= '9' && strlen(room_input) < 6) {
            size_t n = strlen(room_input);
            room_input[n] = (char)key;
            room_input[n + 1] = '\0';
        }
    if (IsKeyPressed(KEY_BACKSPACE) && room_input[0])
        room_input[strlen(room_input) - 1] = '\0';

    Rectangle box = {cx - 120, BOARD_Y + 230, 120, 52};
    DrawRectangleRounded(box, 0.2f, 6, (Color){50, 52, 60, 255});
    text(room_input[0] ? room_input : "房號", box.x + 14, box.y + 14, 24, room_input[0] ? TEXT : DIM);
    int can_join = s->phase == PH_LOBBY && room_input[0];
    if (button("加入", (Rectangle){cx + 10, BOARD_Y + 230, 110, 52}, can_join) ||
        (can_join && IsKeyPressed(KEY_ENTER)))
        session_join_room(s, atoi(room_input));
}

static void room_ui(Session *s)
{
    float cx = BOARD_X + MAP_W * TILE / 2.0f;
    char buf[64];
    snprintf(buf, sizeof(buf), "房號 %d", s->room_id);
    text(buf, cx - text_w(buf, 40) / 2, BOARD_Y + 80, 40, TEXT);
    const char *who = s->opponent[0] ? s->opponent : "等待對手加入…";
    text(who, cx - text_w(who, 24) / 2, BOARD_Y + 150, 24, DIM);
    if (button(s->ready_sent ? "已準備" : "準備", (Rectangle){cx - 110, BOARD_Y + 220, 220, 52}, !s->ready_sent))
        session_ready(s);
    if (button("離開", (Rectangle){cx - 110, BOARD_Y + 290, 220, 44}, 1))
        session_leave(s);
}

/* 動作列：移動 / 射擊 / 近戰 / 技能 / 結束 / 投降，也可以按 1–4、E */
static void action_bar(Session *s)
{
    GameState *g = &s->g;
    int can = session_can_act(s);
    if (g->active_unit != mode_unit) {
        mode_unit = g->active_unit;
        mode = MODE_MOVE;
    }

    float x = BOARD_X, y = BOARD_Y + MAP_H * TILE + 12, w = 112, h = 40, gap = 8;
    const char *skill = can ? SKILL_NAME[g->units[g->active_unit].type] : "技能"; /* 對手的隊員不顯示 */
    const char *labels[4] = {"移動 1", "射擊 2", "近戰 3", NULL};
    char skill_label[32];
    snprintf(skill_label, sizeof(skill_label), "%s 4", skill);
    labels[3] = skill_label;

    for (int i = 0; i < 4; i++) {
        Rectangle r = {x + i * (w + gap), y, w, h};
        if (can && (int)mode == i)
            DrawRectangleRounded((Rectangle){r.x - 3, r.y - 3, r.width + 6, r.height + 6}, 0.3f, 6,
                                 (Color){255, 220, 80, 255});
        if (button(labels[i], r, can) || (can && IsKeyPressed(KEY_ONE + i))) {
            mode = (ActMode)i;
            /* 瞄準不用選目標，按下去就送 */
            if (mode == MODE_SKILL && g->units[g->active_unit].type == UNIT_SNIPER) {
                session_aim(s);
                mode = MODE_SHOOT;
            }
        }
    }
    if (button("結束行動 E", (Rectangle){x + 4 * (w + gap) + 16, y, 130, h}, can) || (can && IsKeyPressed(KEY_E)))
        session_end(s);
    if (button("投降", (Rectangle){x + 4 * (w + gap) + 16 + 138, y, 80, h}, s->phase == PH_PLAYING))
        session_leave(s);
}

static void play_input(Session *s)
{
    GameState *g = &s->g;
    action_bar(s);

    if (!session_my_turn(s) || !IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
        return;
    Vector2 m = GetMousePosition();
    int x = (int)((m.x - BOARD_X) / TILE), y = (int)((m.y - BOARD_Y) / TILE);
    if (m.x < BOARD_X || m.y < BOARD_Y || !in_bounds(x, y))
        return;
    int who = unit_at(g, x, y);

    if (g->active_unit == -1) {
        if (who >= 0)
            session_activate(s, who);
        return;
    }
    switch (mode) {
    case MODE_MOVE:
        session_move(s, x, y);
        break;
    case MODE_SHOOT:
        session_shoot(s, who);
        break;
    case MODE_MELEE:
        session_melee(s, who);
        break;
    case MODE_SKILL:
        switch (g->units[g->active_unit].type) {
        case UNIT_ASSAULT: {
            int cx, cy;
            if (session_charge_spot(s, who, &cx, &cy))
                session_charge(s, who, cx, cy);
            else
                session_charge(s, who, -1, -1); /* 讓 session 顯示不能衝鋒的原因 */
            break;
        }
        case UNIT_MEDIC: session_heal(s, who); break;
        case UNIT_SCOUT: session_mark(s, who); break;
        default: break;
        }
        break;
    }
}

static void over_ui(Session *s)
{
    float cx = BOARD_X + MAP_W * TILE / 2.0f;
    DrawRectangle(BOARD_X, BOARD_Y + MAP_H * TILE / 2 - 70, MAP_W * TILE, 140, (Color){0, 0, 0, 170});
    const char *msg = s->g.winner_seat < 0 ? "平手" : s->g.winner_seat == s->seat ? "你贏了" : "你輸了";
    text(msg, cx - text_w(msg, 48) / 2, BOARD_Y + MAP_H * TILE / 2.0f - 56, 48, TEXT);
    if (button("回大廳", (Rectangle){cx - 90, BOARD_Y + MAP_H * TILE / 2.0f + 8, 180, 46}, 1))
        session_leave(s);
}

int gui_run(App *a, const char *shot_path, const char *font_path)
{
    SetConfigFlags(FLAG_MSAA_4X_HINT);
    SetTraceLogLevel(LOG_WARNING);
    InitWindow(WIN_W, WIN_H, "warchess");
    SetTargetFPS(60);
    load_fonts(font_path);
    /* 先把固定會用到的中文載進來，少一點第一幀的缺字 */
    note_glyphs("戰棋第回合比分輪到你對手行動中局結束房間席位藍紅突擊狙血射程已動陣亡啟剩點開始移射命沒結束，：（）");
    reload_font();

    Session *s = &a->s;
    int frames_playing = 0, frames_total = 0;
    int shot_done = 0;
    int shot_wait = -1; /* 條件成立後再等幾幀才拍，讓新出現的字先載入 */

    while (!WindowShouldClose() && !a->quit) {
        app_pump(a);
        frames_total++;
        if (s->phase == PH_PLAYING)
            frames_playing++;

        BeginDrawing();
        ClearBackground(BG);
        draw_top_bar(s);
        int flash = s->last_shot_target >= 0 && (int)(GetTime() * 6) % 2 == 0;
        switch (s->phase) {
        case PH_HELLO:
        case PH_CLOSED:
            text(s->phase == PH_HELLO ? "連線中…" : "連線中斷", BOARD_X + 40, BOARD_Y + 60, 30, TEXT);
            break;
        case PH_LOBBY:
            lobby_ui(s);
            break;
        case PH_ROOM:
            room_ui(s);
            break;
        case PH_PLAYING:
            draw_board(s, flash);
            play_input(s);
            break;
        case PH_OVER:
            draw_board(s, 0);
            over_ui(s);
            break;
        }
        draw_panel(s);
        EndDrawing();
        reload_font();

        /* 測試用截圖：開戰一段時間後或對局結束時，存檔就結束 */
        /* 一直沒開戰（例如只想拍大廳或房間）就在 4 秒時拍 */
        if (shot_path && !shot_done &&
            (frames_playing >= 150 || s->phase == PH_OVER || (frames_playing == 0 && frames_total >= 240)) &&
            shot_wait < 0)
            shot_wait = 10;
        if (shot_wait > 0)
            shot_wait--;
        if (shot_path && !shot_done && shot_wait == 0) {
            Image img = LoadImageFromScreen();
            ExportImage(img, shot_path);
            UnloadImage(img);
            shot_done = 1;
            a->quit = 1;
        }
    }

    if (cjk_ok)
        UnloadFont(cjk);
    if (latin_ok)
        UnloadFont(latin);
    CloseWindow();
    return s->phase == PH_CLOSED ? 1 : 0;
}
