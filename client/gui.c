/* gui.c — raylib 平面畫面與滑鼠操作（只用 raylib 畫圖，不用它的網路功能）
 *
 * 操作：
 *   大廳：按「開房間」，或輸入房號後按「加入」
 *   房間：按「準備」
 *   對局：點自己的隊員啟動 → 點綠色格子移動、點紅框敵人射擊；E 或「結束行動」結束
 *   對局結束：按「回大廳」
 */
#include "gui.h"
#include "sfx.h"
#include "voxel.h"
#include "sprites.h"

#include <math.h>
#include <raylib.h>
#include <raymath.h>
#include <rlgl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef PLATFORM_WEB
#include <emscripten.h>
#include <emscripten/html5.h>
#endif

#define VIEW_W 820 /* 3D 棋盤的視窗大小 */
#define VIEW_H 560
#define BOARD_X 20
#define BOARD_Y 64
#define PANEL_X (BOARD_X + VIEW_W + 24)
#define WIN_W (PANEL_X + 380)
#define WIN_H (BOARD_Y + VIEW_H + 110)

static const Color BG = {24, 26, 32, 255};
static const Color TILE_COLOR[TILE_TYPE_COUNT] = {
    [TILE_PLAIN] = {214, 206, 180, 255},
    [TILE_FOREST] = {104, 150, 90, 255},
    [TILE_MOUNTAIN] = {150, 130, 110, 255},
    [TILE_RIVER] = {80, 140, 200, 255},
};
static const Color SEAT_COLOR[NUM_SEATS] = {{52, 120, 220, 255}, {214, 64, 64, 255}};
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

/* 畫面縮放倍率，見 update_scale() */
static float g_scale = 1;

/* 每一幀開始、以及畫完 3D 之後都要重新套用（EndMode3D 會把矩陣重設） */
static void apply_scale(void)
{
    if (g_scale != 1)
        rlScalef(g_scale, g_scale, 1);
}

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
        "/mnt/c/Windows/Fonts/NotoSansTC-VF.ttf",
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
        int cps[140], k = 0;
        for (int i = 32; i < 127; i++)
            cps[k++] = i;
        cps[k++] = 0xB7;   /* · */
        cps[k++] = 0x2026; /* … */
        for (int a = 0x2190; a <= 0x2193; a++)
            cps[k++] = a; /* ← ↑ → ↓ */
        cps[k++] = 0x2265; /* ≥ */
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
    int clicked = hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    if (clicked)
        sfx_play(SFX_CLICK);
    return clicked;
}


/* ---- 動作模式：先選要做什麼，再點目標 ---- */

typedef enum {
    MODE_MOVE = 0,
    MODE_ATTACK, /* 基本攻擊（射擊或近戰，看兵種） */
    MODE_SKILL1, /* 第一個技能 */
    MODE_SKILL2, /* 第二個技能 */
} ActMode;

static ActMode mode = MODE_MOVE;
static int pick_pending = -1; /* 點一次只是選取（看單位卡），再點一次（或按空白鍵）才啟動 */
static int mode_unit = -1; /* 換人啟動時把模式重設成移動 */

static int mode_slot(void)
{
    return mode == MODE_SKILL1 ? 0 : mode == MODE_SKILL2 ? 1 : -1;
}

/* 命中機率（百分比），已算進優勢劣勢；擲 1 一定沒中、擲 20 一定命中 */
static int hit_chance(const GameState *g, int a, int t, AttackKind kind)
{
    int need = hit_need(g, a, t, kind);
    float p = (float)(DICE_SIDES - need + 1) / DICE_SIDES;
    p = p < 0.05f ? 0.05f : p > 0.95f ? 0.95f : p;
    int m = attack_mode(g, a, t, kind);
    if (m > 0)
        p = 1 - (1 - p) * (1 - p);
    else if (m < 0)
        p = p * p;
    return (int)(p * 100 + 0.5f);
}

/* 這次攻擊實際採用的那顆 d20 */
static int used_roll(const GameState *g, const Event *e)
{
    if (!e->roll2)
        return e->roll;
    int m = attack_mode(g, e->unit, e->target, e->kind);
    return m > 0 ? (e->roll > e->roll2 ? e->roll : e->roll2) : (e->roll < e->roll2 ? e->roll : e->roll2);
}

/* 這一格在目前模式下能不能點，以及要畫什麼顏色的框；回傳 0 表示不能點 */
static int is_target_hint(Session *s, int who, Color *col, int *chance)
{
    GameState *g = &s->g;
    int me = s->seat, act = g->active_unit;
    *chance = -1;
    if (!session_can_act(s) || who < 0)
        return 0;
    const Unit *a = &g->units[act];
    if (mode == MODE_ATTACK) {
        AttackKind k = stats_of(a)->range > 0 ? ATK_SHOOT : ATK_MELEE;
        if ((k == ATK_SHOOT ? validate_shoot(g, me, act, who) : validate_melee(g, me, act, who)) != OK)
            return 0;
        *col = SHOOT_HINT;
        *chance = hit_chance(g, act, who, k);
        return 1;
    }
    int slot = mode_slot();
    if (slot < 0)
        return 0;
    const SkillInfo *sk = &SKILLS[unit_skill(a, slot)];
    if (sk->target != TGT_ENEMY && sk->target != TGT_ALLY)
        return 0; /* 選格子的技能看範圍預覽，不框單位 */
    if (validate_skill(g, me, act, slot, g->units[who].x, g->units[who].y) != OK)
        return 0;
    *col = sk->target == TGT_ALLY ? HEAL_HINT : (Color){255, 140, 40, 255};
    if (sk->target == TGT_ENEMY && unit_skill(a, slot) != SK_MARK && unit_skill(a, slot) != SK_CHAIN)
        *chance = hit_chance(g, act, who, sk->range == 1 ? ATK_MELEE : ATK_SHOOT);
    return 1;
}

/* ---- 3D 棋盤 ----
 * 世界座標：格子 (x, y) 的中心在 (x + 0.5, 高度, y + 0.5)；y 軸朝上。
 * 正交相機從斜上方往下看（俯角 40°、預設偏 30°），可以用 ←／→ 每次轉 45°。
 * 棋盤畫在左邊 VIEW_W × VIEW_H 的區域：用 rlViewport 限制範圍，投影也照這個區域的比例重設，
 * 這樣不用 RenderTexture，視窗的 MSAA 反鋸齒還有效。 */

#define CAM_PITCH 40.0f
#define CAM_YAW0 30.0f /* 預設斜 30°，看起來比較立體 */
#define CAM_FOVY 11.8f /* 正交相機看到的高度（世界單位），越小棋盤越大 */
#define UNIT_SCALE 1.25f

static Camera3D cam;
static float yaw_cur = 0, yaw_target = 0;
static float pitch_cur = CAM_PITCH, pitch_target = CAM_PITCH; /* ↑／↓ 調整俯角，越大越接近正上方 */
#define ZOOM0 1.2f /* 預設比整張地圖剛好放進畫面再放大 20% */
static float zoom_cur = ZOOM0, zoom_target = ZOOM0; /* 滾輪縮放 */
static float pan_x = 0, pan_z = 0;                  /* 右鍵拖曳平移（看的中心點離地圖中心多遠） */
static double shake_t0 = -10;                       /* 畫面震動開始的時間（爆擊、掉河） */
static float shake_amp = 0;
static int yaw_for_seat = -1;
static float disp_x[NUM_UNITS], disp_z[NUM_UNITS]; /* 畫面上的位置，平滑追上實際位置 */
static int disp_ready = 0;
static int fx_seen = 0;
static double fx_time = -10;
static int fx_from, fx_to, fx_hit, fx_melee;
static Vector3 fx_a, fx_b;
static int hover_x = -1, hover_y = -1;

static float tile_top(const GameState *g, int x, int y)
{
    switch (g->map.tiles[y][x]) {
    case TILE_FOREST: return 0.26f;
    case TILE_MOUNTAIN: return 0.55f;
    case TILE_RIVER: return 0.06f;
    default: return 0.2f;
    }
}

static void update_camera(Session *s, float dt)
{
    if (yaw_for_seat != s->seat && s->seat >= 0) {
        /* 讓自己的隊伍在左邊：席位 1 轉 180° */
        yaw_for_seat = s->seat;
        yaw_target = yaw_cur = CAM_YAW0 + (s->seat == 1 ? 180.0f : 0.0f);
    }
    if (IsKeyPressed(KEY_LEFT))
        yaw_target -= 45;
    if (IsKeyPressed(KEY_RIGHT))
        yaw_target += 45;
    if (IsKeyPressed(KEY_UP))
        pitch_target = fminf(85.0f, pitch_target + 15);
    if (IsKeyPressed(KEY_DOWN))
        pitch_target = fmaxf(25.0f, pitch_target - 15);
    yaw_cur += (yaw_target - yaw_cur) * fminf(1.0f, dt * 8);
    pitch_cur += (pitch_target - pitch_cur) * fminf(1.0f, dt * 8);

    /* 縮放與平移：只在滑鼠在棋盤上時才吃滾輪和右鍵 */
    Vector2 m = GetMousePosition();
    int on_board = m.x >= BOARD_X && m.y >= BOARD_Y && m.x < BOARD_X + VIEW_W && m.y < BOARD_Y + VIEW_H;
    float wheel = on_board ? GetMouseWheelMove() : 0;
    if (wheel != 0)
        zoom_target *= powf(1.12f, wheel);
    if (IsKeyPressed(KEY_EQUAL) || IsKeyPressed(KEY_KP_ADD))
        zoom_target *= 1.2f;
    if (IsKeyPressed(KEY_MINUS) || IsKeyPressed(KEY_KP_SUBTRACT))
        zoom_target /= 1.2f;
    zoom_target = fminf(2.5f, fmaxf(0.8f, zoom_target));
    zoom_cur += (zoom_target - zoom_cur) * fminf(1.0f, dt * 10);
    float yr = yaw_cur * DEG2RAD, pr = pitch_cur * DEG2RAD, dist = 30;
    /* 右鍵（或中鍵）按著拖曳：左右旋轉、上下調俯角 */
    if (on_board && (IsMouseButtonDown(MOUSE_BUTTON_RIGHT) || IsMouseButtonDown(MOUSE_BUTTON_MIDDLE))) {
        Vector2 d = GetMouseDelta();
        yaw_target -= d.x * 0.4f;
        pitch_target = fminf(85.0f, fmaxf(25.0f, pitch_target + d.y * 0.25f));
        yaw_cur = yaw_target; /* 拖曳時直接跟手，不要延遲 */
        pitch_cur = pitch_target;
        yr = yaw_cur * DEG2RAD;
        pr = pitch_cur * DEG2RAD;
    }
    /* WASD 平移：W 往畫面上方、D 往畫面右方，速度跟縮放成反比 */
    {
        float mx = (float)(IsKeyDown(KEY_D) - IsKeyDown(KEY_A));
        float my = (float)(IsKeyDown(KEY_W) - IsKeyDown(KEY_S));
        if (mx != 0 || my != 0) {
            float sp = 7.0f / zoom_cur * dt;
            float rx = cosf(yr), rz = -sinf(yr), fx = -sinf(yr), fz = -cosf(yr); /* 地面上的畫面右方、畫面上方 */
            pan_x += (mx * rx + my * fx) * sp;
            pan_z += (mx * rz + my * fz) * sp;
        }
    }
    if (IsKeyPressed(KEY_R)) { /* 重設視角 */
        zoom_target = ZOOM0;
        pan_x = pan_z = 0;
        pitch_target = CAM_PITCH;
        yaw_target = CAM_YAW0 + (s->seat == 1 ? 180.0f : 0.0f);
    }
    pan_x = fminf(MAP_W / 2.0f, fmaxf(-MAP_W / 2.0f, pan_x));
    pan_z = fminf(MAP_H / 2.0f, fmaxf(-MAP_H / 2.0f, pan_z));

    Vector3 center = {MAP_W / 2.0f + pan_x, 0, MAP_H / 2.0f + pan_z};
    double st = GetTime() - shake_t0;
    if (st >= 0 && st < 0.35) { /* 震動：中心點快速抖動，越來越小 */
        float k = shake_amp * (float)(1 - st / 0.35);
        center.x += k * sinf((float)st * 90);
        center.z += k * cosf((float)st * 77);
    }
    cam.position = (Vector3){center.x + sinf(yr) * cosf(pr) * dist, sinf(pr) * dist,
                             center.z + cosf(yr) * cosf(pr) * dist};
    cam.target = center;
    cam.up = (Vector3){0, 1, 0};
    cam.fovy = CAM_FOVY / zoom_cur;
    cam.projection = CAMERA_ORTHOGRAPHIC;
}

static void quad(Vector3 a, Vector3 b, Vector3 c, Vector3 d, Color col)
{
    DrawTriangle3D(a, b, c, col);
    DrawTriangle3D(a, c, d, col);
}

/* 有明暗的方塊：上面最亮，東西向的側面最暗，像是光從固定方向照下來 */
static void shaded_box(Vector3 c, float sx, float sy, float sz, Color col)
{
    float x0 = c.x - sx / 2, x1 = c.x + sx / 2, y0 = c.y - sy / 2, y1 = c.y + sy / 2, z0 = c.z - sz / 2,
          z1 = c.z + sz / 2;
    Color side_z = ColorBrightness(col, -0.18f), side_x = ColorBrightness(col, -0.32f);
    quad((Vector3){x0, y1, z0}, (Vector3){x0, y1, z1}, (Vector3){x1, y1, z1}, (Vector3){x1, y1, z0}, col);
    quad((Vector3){x0, y0, z1}, (Vector3){x1, y0, z1}, (Vector3){x1, y1, z1}, (Vector3){x0, y1, z1}, side_z);
    quad((Vector3){x0, y0, z0}, (Vector3){x0, y1, z0}, (Vector3){x1, y1, z0}, (Vector3){x1, y0, z0}, side_z);
    quad((Vector3){x1, y0, z0}, (Vector3){x1, y1, z0}, (Vector3){x1, y1, z1}, (Vector3){x1, y0, z1}, side_x);
    quad((Vector3){x0, y0, z0}, (Vector3){x0, y0, z1}, (Vector3){x0, y1, z1}, (Vector3){x0, y1, z0}, side_x);
}

static void draw_terrain(const GameState *g)
{
    for (int y = 0; y < MAP_H; y++)
        for (int x = 0; x < MAP_W; x++) {
            Tile t = g->map.tiles[y][x];
            float h = tile_top(g, x, y);
            Color c = TILE_COLOR[t];
            if (t == TILE_PLAIN && (x + y) % 2)
                c = ColorBrightness(c, -0.06f);
            float cx = x + 0.5f, cz = y + 0.5f;
            shaded_box((Vector3){cx, h / 2 - 0.3f, cz}, 0.98f, h + 0.6f, 0.98f, c);
            if (t == TILE_FOREST) {
                const float off[3][2] = {{-0.22f, -0.18f}, {0.2f, -0.1f}, {-0.02f, 0.22f}};
                for (int k = 0; k < 3; k++) {
                    Vector3 base = {cx + off[k][0], h, cz + off[k][1]};
                    DrawCylinder(base, 0.04f, 0.04f, 0.12f, 6, (Color){90, 60, 40, 255});
                    base.y += 0.1f;
                    DrawCylinder(base, 0, 0.17f, 0.42f, 8, (Color){48, 105, 52, 255});
                    DrawCylinderWires(base, 0, 0.17f, 0.42f, 8, (Color){30, 70, 34, 255});
                }
            } else if (t == TILE_MOUNTAIN) {
                Vector3 base = {cx - 0.08f, h, cz - 0.05f};
                DrawCylinder(base, 0, 0.42f, 0.55f, 5, (Color){128, 112, 96, 255});
                DrawCylinderWires(base, 0, 0.42f, 0.55f, 5, (Color){90, 78, 66, 255});
                base = (Vector3){cx + 0.2f, h, cz + 0.18f};
                DrawCylinder(base, 0, 0.26f, 0.34f, 5, (Color){140, 124, 106, 255});
            }
        }
}


static int is_target_hint(Session *s, int who, Color *col, int *chance); /* 下面定義 */
static void draw_round_banner(Session *s);

/* 輪到我、還沒選人時，這名隊員可以點來啟動 */
static int can_pick(const Session *s, int i)
{
    const GameState *g = &s->g;
    return session_my_turn(s) && g->active_unit == -1 && validate_activate(g, s->seat, i) == OK;
}

static Vector3 unit_base(const GameState *g, int i)
{
    int tx = (int)floorf(disp_x[i]), ty = (int)floorf(disp_z[i]);
    if (tx < 0) tx = 0;
    if (tx >= MAP_W) tx = MAP_W - 1;
    if (ty < 0) ty = 0;
    if (ty >= MAP_H) ty = MAP_H - 1;
    return (Vector3){disp_x[i], tile_top(g, tx, ty), disp_z[i]};
}

/* 簡單的動作：攻擊時往目標衝一下、被打中往後縮一下（在 play_event_fx 裡設定） */
static double lunge_t0[NUM_UNITS], recoil_t0[NUM_UNITS];
static int lunge_to[NUM_UNITS];

/* 單位的立體造型：身體、頭，加上各職業的配件 */
static void draw_unit3d(Session *s, int i, int flash)
{
    GameState *g = &s->g;
    Unit *u = &g->units[i];
    Vector3 b = unit_base(g, i);
    Color col = SEAT_COLOR[u->owner_seat];
    if (u->done)
        col = ColorBrightness(col, -0.45f);
    if (flash)
        col = WHITE;
    Color dark = ColorBrightness(col, -0.4f);
    /* 第三段才會給各陣營專屬造型；先把新兵種對應到四種基本造型 */
    int style;
    switch (u->type) {
    case U_LONGBOW: case U_DW_GUNNER: case U_DW_RUNESMITH: case U_GS_SPEAR: case U_PL_ARCHER: style = 1; break;          /* 長兵器 */
    case U_PRIEST: case U_GS_SHAMAN: case U_PL_PRIEST: case U_PL_LEECH: style = 2; break; /* 施法 */
    case U_RANGER: case U_GS_GOBLIN: case U_PL_BANNER: style = 3; break;                            /* 輕裝 */
    default: style = 0; break;                                                                       /* 近戰 */
    }
    float scale = style == 3 ? 0.85f : 1.0f;
    if (u->type == U_GS_GOBLIN)
        scale = 0.7f;
    if (u->type == U_GS_TROLL || u->type == U_PL_HULK || u->type == U_DW_SHIELD)
        scale = 1.2f;
    float face = u->owner_seat == 0 ? 1.0f : -1.0f; /* 武器朝向敵方 */

    if (i == g->active_unit)
        DrawCylinder((Vector3){b.x, b.y + 0.005f, b.z}, 0.42f, 0.42f, 0.02f, 24, (Color){255, 220, 80, 255});
    if (i == pick_pending) /* 選取中：白色的雙圈 */
        for (int k = 0; k < 2; k++)
            DrawCircle3D((Vector3){b.x, b.y + 0.04f + k * 0.02f, b.z}, 0.5f + k * 0.04f,
                         (Vector3){1, 0, 0}, 90, WHITE);
    if (can_pick(s, i)) { /* 可以啟動：腳下一圈會呼吸的綠環 */
        float pulse = 0.5f + 0.5f * sinf((float)GetTime() * 5);
        DrawCylinder((Vector3){b.x, b.y + 0.004f, b.z}, 0.44f, 0.44f, 0.02f, 24,
                     Fade((Color){90, 240, 130, 255}, 0.35f + 0.4f * pulse));
        DrawCircle3D((Vector3){b.x, b.y + 0.03f, b.z}, 0.46f + 0.04f * pulse, (Vector3){1, 0, 0}, 90,
                     (Color){120, 255, 150, 255});
    }
    DrawCylinder((Vector3){b.x, b.y + 0.01f, b.z}, 0.3f, 0.3f, 0.02f, 16, (Color){0, 0, 0, 60}); /* 影子 */

    if (sprites_has(u->type) || vox_has(u->type)) {
        /* 像素圖立牌或體素模型：底座是隊伍色的圓盤，模型面向敵方；攻擊時轉向目標並往前衝 */
        DrawCylinder((Vector3){b.x, b.y + 0.012f, b.z}, 0.34f, 0.36f, 0.035f, 24, ColorBrightness(SEAT_COLOR[u->owner_seat], -0.2f));
        float yaw = u->owner_seat == 0 ? 0.0f : 180.0f;
        double now = GetTime();
        Vector3 p = b;
        p.y += 0.035f;
        double lt = now - lunge_t0[i];
        if (lt >= 0 && lt < 0.45 && lunge_to[i] >= 0) {
            Vector3 t = unit_base(g, lunge_to[i]);
            float dx = t.x - b.x, dz = t.z - b.z, len = sqrtf(dx * dx + dz * dz);
            if (len > 0.01f) {
                yaw = atan2f(-dz, dx) * RAD2DEG;
                float k = (float)sin(lt / 0.45 * PI) * 0.22f;
                p.x += dx / len * k;
                p.z += dz / len * k;
            }
        }
        double rt = now - recoil_t0[i];
        if (rt >= 0 && rt < 0.3) {
            float k = (float)sin(rt / 0.3 * PI) * 0.12f;
            p.x -= cosf(yaw * DEG2RAD) * k;
            p.z += sinf(yaw * DEG2RAD) * k;
        }
        p.y += 0.015f * sinf((float)now * 2.2f + i * 1.7f); /* 待機時輕輕上下 */
        Color tint = u->done ? (Color){150, 150, 155, 255} : WHITE;
        if (flash)
            tint = (Color){255, 150, 150, 255};
        if (sprites_has(u->type))
            sprites_draw(u->type, u->owner_seat, cam, p, yaw, sprites_height(u->type), tint);
        else
            vox_draw(u->type, u->owner_seat, p, yaw, 1.0f, tint);
        return;
    }

    /* 以腳底為中心整個放大；raylib 的形狀函式會套用 rlgl 目前的矩陣 */
    rlPushMatrix();
    rlTranslatef(b.x, b.y, b.z);
    rlScalef(UNIT_SCALE, UNIT_SCALE, UNIT_SCALE);
    rlTranslatef(-b.x, -b.y, -b.z);

    float body_h = 0.42f * scale, body_r = (style == 0 ? 0.22f : 0.18f) * scale;
    DrawCylinder(b, body_r * 0.85f, body_r, body_h, 12, col);
    DrawCylinderWires(b, body_r * 0.85f, body_r, body_h, 12, dark);
    Vector3 head = {b.x, b.y + body_h + 0.12f * scale, b.z};
    DrawSphere(head, 0.13f * scale, ColorBrightness(col, 0.25f));

    switch (style) {
    case 0: /* 肩甲加短槍 */
        shaded_box((Vector3){b.x, b.y + body_h - 0.04f, b.z}, 0.52f, 0.1f, 0.24f, dark);
        shaded_box((Vector3){b.x + 0.22f * face, b.y + 0.26f, b.z + 0.1f}, 0.3f, 0.07f, 0.07f, (Color){50, 50, 50, 255});
        break;
    case 1: /* 長槍 */
        shaded_box((Vector3){b.x + 0.3f * face, b.y + 0.3f, b.z + 0.08f}, 0.72f, 0.05f, 0.05f, (Color){40, 40, 40, 255});
        break;
    case 2: /* 頭上的紅十字 */
        shaded_box((Vector3){head.x, head.y + 0.22f, head.z}, 0.26f, 0.08f, 0.08f, (Color){230, 40, 40, 255});
        shaded_box((Vector3){head.x, head.y + 0.22f, head.z}, 0.08f, 0.08f, 0.26f, (Color){230, 40, 40, 255});
        break;
    case 3: /* 天線 */
        DrawCylinder((Vector3){b.x - 0.1f, head.y, b.z - 0.05f}, 0.012f, 0.012f, 0.4f, 4, (Color){40, 40, 40, 255});
        DrawSphere((Vector3){b.x - 0.1f, head.y + 0.42f, b.z - 0.05f}, 0.035f, (Color){240, 80, 80, 255});
        break;
    default:
        break;
    }
    if (u->st[ST_MARK]) /* 被標記：頭上的黃色準星環 */
        DrawCircle3D((Vector3){head.x, head.y + 0.35f, head.z}, 0.16f, (Vector3){1, 0, 0}, 90, MARK_HINT);
    rlPopMatrix();
}

/* 每一幀：把畫面上的位置往實際位置靠，看起來是走過去的 */
static void animate_units(const GameState *g, float dt)
{
    for (int i = 0; i < NUM_UNITS; i++) {
        float tx = g->units[i].x + 0.5f, tz = g->units[i].y + 0.5f;
        if (!disp_ready || fabsf(tx - disp_x[i]) + fabsf(tz - disp_z[i]) > 8) {
            disp_x[i] = tx;
            disp_z[i] = tz;
            continue;
        }
        float k = fminf(1.0f, dt * 9);
        disp_x[i] += (tx - disp_x[i]) * k;
        disp_z[i] += (tz - disp_z[i]) * k;
    }
    disp_ready = 1;
}

/* 滑鼠指到哪一格：從滑鼠打一條射線，看先撞到哪個格子或單位 */
/* 滑鼠指到哪一格：從滑鼠打一條射線，只跟每一格的「頂面」和單位的身體比對，取最近的。
 * 不拿整個方塊比對，前排方塊的側面、山、樹才不會擋住後排的格子。 */
static void pick_tile(const GameState *g)
{
    hover_x = hover_y = -1;
    Vector2 m = GetMousePosition();
    if (m.x < BOARD_X || m.y < BOARD_Y || m.x >= BOARD_X + VIEW_W || m.y >= BOARD_Y + VIEW_H)
        return;
    Ray ray = GetScreenToWorldRayEx((Vector2){m.x - BOARD_X, m.y - BOARD_Y}, cam, VIEW_W, VIEW_H);
    float best = 1e9f;
    for (int y = 0; y < MAP_H; y++)
        for (int x = 0; x < MAP_W; x++) {
            float h = tile_top(g, x, y);
            RayCollision rc = GetRayCollisionQuad(ray, (Vector3){(float)x, h, (float)y}, (Vector3){(float)x, h, y + 1.0f},
                                                  (Vector3){x + 1.0f, h, y + 1.0f}, (Vector3){x + 1.0f, h, (float)y});
            if (rc.hit && rc.distance < best) {
                best = rc.distance;
                hover_x = x;
                hover_y = y;
            }
        }
    for (int i = 0; i < NUM_UNITS; i++) { /* 點到單位身上也算它那一格 */
        if (!unit_alive(&g->units[i]))
            continue;
        Vector3 b = unit_base(g, i);
        float r = 0.28f * UNIT_SCALE, top = 0.9f * UNIT_SCALE;
        BoundingBox box = {{b.x - r, b.y, b.z - r}, {b.x + r, b.y + top, b.z + r}};
        RayCollision rc = GetRayCollisionBox(ray, box);
        if (rc.hit && rc.distance < best) {
            best = rc.distance;
            hover_x = g->units[i].x;
            hover_y = g->units[i].y;
        }
    }
}

/* ---- 範圍預覽 ---- */

/* 威脅範圍：u 這一輪走得到的格子（1），以及從那些格子打得到的格子（2） */
static unsigned char threat[MAP_H][MAP_W];

static void compute_threat(const GameState *g, int u)
{
    const Unit *me = &g->units[u];
    const UnitStats *st = stats_of(me);
    int budget = move_budget(g, u);
    int dist[MAP_H][MAP_W];
    for (int y = 0; y < MAP_H; y++)
        for (int x = 0; x < MAP_W; x++) {
            dist[y][x] = 1 << 20;
            threat[y][x] = 0;
        }
    /* 簡單的 Bellman-Ford：地圖只有 117 格，反覆放鬆到不變為止 */
    dist[me->y][me->x] = 0;
    static const int dx[] = {1, -1, 0, 0}, dy[] = {0, 0, 1, -1};
    for (int changed = 1; changed;) {
        changed = 0;
        for (int y = 0; y < MAP_H; y++)
            for (int x = 0; x < MAP_W; x++) {
                if (dist[y][x] >= budget)
                    continue;
                for (int k = 0; k < 4; k++) {
                    int nx = x + dx[k], ny = y + dy[k];
                    if (nx < 0 || ny < 0 || nx >= MAP_W || ny >= MAP_H)
                        continue;
                    int c = TILE_MOVE_COST[g->map.tiles[ny][nx]];
                    int other = unit_at(g, nx, ny);
                    if (c <= 0 || (other >= 0 && other != u) || dist[y][x] + c > budget || dist[y][x] + c >= dist[ny][nx])
                        continue;
                    dist[ny][nx] = dist[y][x] + c;
                    changed = 1;
                }
            }
    }
    int reach = st->range > 0 ? st->range : 1;
    for (int y = 0; y < MAP_H; y++)
        for (int x = 0; x < MAP_W; x++) {
            if (dist[y][x] > budget)
                continue;
            threat[y][x] = 1;
        }
    for (int y = 0; y < MAP_H; y++)
        for (int x = 0; x < MAP_W; x++) {
            if (threat[y][x] != 1)
                continue;
            for (int ty = 0; ty < MAP_H; ty++)
                for (int tx = 0; tx < MAP_W; tx++)
                    if (!threat[ty][tx] && distance(x, y, tx, ty) <= reach)
                        threat[ty][tx] = 2;
        }
}

/* 滑鼠指著的敵人（沒在選攻擊目標的時候）：要畫它的威脅範圍 */
static int threat_target(Session *s)
{
    const GameState *g = &s->g;
    if (hover_x < 0)
        return -1;
    int who = unit_at(g, hover_x, hover_y);
    if (who < 0 || seat_of_unit(who) == s->seat)
        return -1;
    if (session_can_act(s) && mode != MODE_MOVE)
        return -1; /* 正在選攻擊或技能的目標：顯示命中率就好 */
    return who;
}

/* 移動模式指著一格走得到的格子：假裝走過去，看從那格打得到誰（用來預覽命中率） */
static int preview_from(Session *s, GameState *out)
{
    GameState *g = &s->g;
    int act = session_can_act(s) ? g->active_unit : -1;
    if (act < 0 || mode != MODE_MOVE || hover_x < 0 || validate_move(g, s->seat, act, hover_x, hover_y) != OK)
        return -1;
    *out = *g;
    out->units[act].x = hover_x;
    out->units[act].y = hover_y;
    return act;
}

static void draw_hints3d(Session *s)
{
    GameState *g = &s->g;
    int act = session_can_act(s) ? g->active_unit : -1;
    rlDisableDepthMask(); /* 半透明的提示不要擋住後面的東西 */
    for (int y = 0; y < MAP_H; y++)
        for (int x = 0; x < MAP_W; x++) {
            float h = tile_top(g, x, y) + 0.015f;
            if (act >= 0 && mode == MODE_MOVE && validate_move(g, s->seat, act, x, y) == OK)
                DrawCube((Vector3){x + 0.5f, h, y + 0.5f}, 0.9f, 0.02f, 0.9f, Fade((Color){80, 220, 120, 255}, 0.55f));
        }
    /* 攻擊範圍：啟動中的隊員一直畫出來（淡），選射擊或近戰時更明顯。
     * 移動模式下指著走得到的格子時，改從那一格算，走之前就知道過去能打到哪 */
    if (act >= 0 && (mode == MODE_MOVE || mode == MODE_ATTACK)) {
        const UnitStats *st = stats_of(&g->units[act]);
        int reach = st->range > 0 ? st->range : 1;
        int ox = g->units[act].x, oy = g->units[act].y;
        if (mode == MODE_MOVE && hover_x >= 0 && validate_move(g, s->seat, act, hover_x, hover_y) == OK) {
            ox = hover_x;
            oy = hover_y;
        }
        int strong = mode == MODE_ATTACK || ox != g->units[act].x || oy != g->units[act].y;
        for (int y = 0; y < MAP_H; y++)
            for (int x = 0; x < MAP_W; x++)
                if ((x != ox || y != oy) && distance(ox, oy, x, y) <= reach) {
                    float h = tile_top(g, x, y) + 0.02f;
                    Vector3 c = {x + 0.5f, h, y + 0.5f};
                    if (strong)
                        DrawCube(c, 0.92f, 0.015f, 0.92f, Fade((Color){255, 80, 70, 255}, 0.14f));
                    DrawCubeWires(c, 0.9f, 0.015f, 0.9f, Fade((Color){255, 90, 80, 255}, strong ? 0.75f : 0.35f));
                }
    }
    /* 技能：射程畫淡紫框；滑鼠指著（或對自己施放的技能）合法的目標時，作用範圍整片標出來 */
    if (act >= 0 && mode_slot() >= 0) {
        int slot = mode_slot();
        const Unit *a = &g->units[act];
        const SkillInfo *sk = &SKILLS[unit_skill(a, slot)];
        Color sc = sk->affects == 2 ? (Color){90, 230, 120, 255} : (Color){200, 120, 255, 255};
        for (int y = 0; y < MAP_H; y++)
            for (int x = 0; x < MAP_W; x++) {
                if (sk->range <= 0 || distance(a->x, a->y, x, y) > sk->range || (x == a->x && y == a->y))
                    continue;
                if (sk->target == TGT_LINE && x != a->x && y != a->y)
                    continue; /* 直線技能只能往上下左右射 */
                int ok = validate_skill(g, s->seat, act, slot, x, y) == OK; /* 能點的格子框線比較亮 */
                DrawCubeWires((Vector3){x + 0.5f, tile_top(g, x, y) + 0.02f, y + 0.5f}, 0.9f, 0.015f, 0.9f,
                              Fade(sc, ok ? 0.7f : 0.25f));
            }
        int tx = hover_x, ty = hover_y;
        if (sk->target == TGT_SELF) {
            tx = a->x;
            ty = a->y;
        }
        if (tx >= 0 && validate_skill(g, s->seat, act, slot, tx, ty) == OK) {
            unsigned char mark[MAP_H][MAP_W];
            skill_tiles(g, act, slot, tx, ty, mark);
            for (int y = 0; y < MAP_H; y++)
                for (int x = 0; x < MAP_W; x++)
                    if (mark[y][x]) {
                        Vector3 c = {x + 0.5f, tile_top(g, x, y) + 0.025f, y + 0.5f};
                        DrawCube(c, 0.92f, 0.015f, 0.92f, Fade(sc, 0.35f));
                        DrawCubeWires(c, 0.92f, 0.015f, 0.92f, sc);
                    }
        }
    }
    /* 威脅範圍：指著敵人時，它走得到的格子淡紅、打得到的格子紅框 */
    int tt = threat_target(s);
    if (tt >= 0) {
        compute_threat(g, tt);
        for (int y = 0; y < MAP_H; y++)
            for (int x = 0; x < MAP_W; x++) {
                if (!threat[y][x])
                    continue;
                float h = tile_top(g, x, y) + 0.018f;
                Vector3 c = {x + 0.5f, h, y + 0.5f};
                if (threat[y][x] == 1)
                    DrawCube(c, 0.92f, 0.015f, 0.92f, Fade((Color){230, 70, 60, 255}, 0.28f));
                else
                    DrawCubeWires(c, 0.86f, 0.015f, 0.86f, Fade((Color){255, 110, 90, 255}, 0.85f));
            }
    }
    rlEnableDepthMask();
    for (int i = 0; i < NUM_UNITS; i++) {
        Color hc;
        int chance;
        if (!unit_alive(&g->units[i]) || !is_target_hint(s, i, &hc, &chance))
            continue;
        Vector3 b = unit_base(g, i);
        DrawCubeWires((Vector3){b.x, b.y + 0.4f, b.z}, 0.92f, 0.8f, 0.92f, hc);
        DrawCubeWires((Vector3){b.x, b.y + 0.4f, b.z}, 0.95f, 0.83f, 0.95f, hc);
    }
    if (hover_x >= 0) {
        float h = tile_top(g, hover_x, hover_y);
        DrawCubeWires((Vector3){hover_x + 0.5f, h, hover_y + 0.5f}, 0.98f, 0.02f, 0.98f, WHITE);
    }
}

#define DICE_ROLL_SEC 0.55 /* 擲骰動畫的長度；命中的特效和音效等它跑完 */

/* ---- 特效：粒子、光環、光束 ----
 * 都用「開始時間 + 持續時間」描述，每一幀照時間算出樣子，不用逐幀更新狀態。
 * 開始時間可以在未來（例如等擲骰動畫跑完才爆開）。 */
typedef struct {
    Vector3 p, v;
    Color c;
    double t0;
    float life, size, grav;
} Particle;
typedef struct {
    Vector3 c;
    float r0, r1;
    Color col;
    double t0;
    float dur;
} Ring;
typedef struct {
    Vector3 a, b;
    Color col;
    double t0;
    float dur;
} Beam;
#define MAX_PARTICLES 512
#define MAX_RINGS 32
#define MAX_BEAMS 8
static Particle parts[MAX_PARTICLES];
static Ring rings[MAX_RINGS];
static Beam beams[MAX_BEAMS];
static int part_next, ring_next, beam_next;

static float frand(float a, float b)
{
    return a + (b - a) * (float)rand() / (float)RAND_MAX;
}

/* 從 p 往四周噴 n 顆粒子；up 是往上的初速，grav 正的會落下、負的會飄上去 */
static void burst(Vector3 p, int n, Color c, float speed, float up, float life, float size, float grav, double delay)
{
    double t0 = GetTime() + delay;
    for (int i = 0; i < n; i++) {
        Particle *q = &parts[part_next++ % MAX_PARTICLES];
        float a = frand(0, 2 * PI), sp = frand(0.3f, 1) * speed;
        q->p = p;
        q->v = (Vector3){cosf(a) * sp, frand(0.2f, 1) * up, sinf(a) * sp};
        q->c = ColorBrightness(c, frand(-0.2f, 0.25f));
        q->t0 = t0;
        q->life = life * frand(0.6f, 1);
        q->size = size * frand(0.6f, 1.2f);
        q->grav = grav;
    }
}

static void ring(Vector3 c, float r0, float r1, Color col, float dur, double delay)
{
    rings[ring_next++ % MAX_RINGS] = (Ring){c, r0, r1, col, GetTime() + delay, dur};
}

static void beam(Vector3 a, Vector3 b, Color col, float dur, double delay)
{
    beams[beam_next++ % MAX_BEAMS] = (Beam){a, b, col, GetTime() + delay, dur};
}

static void draw_effects3d(void)
{
    double now = GetTime();
    for (int i = 0; i < MAX_PARTICLES; i++) {
        Particle *q = &parts[i];
        float t = (float)(now - q->t0);
        if (q->life <= 0 || t < 0 || t > q->life)
            continue;
        Vector3 p = {q->p.x + q->v.x * t, q->p.y + q->v.y * t - 0.5f * q->grav * t * t, q->p.z + q->v.z * t};
        float f = 1 - t / q->life;
        float sz = q->size * 1.9f * (0.4f + 0.6f * f); /* 粒子的尺寸參數是以前調的，整體放大才看得清楚 */
        DrawCube(p, sz, sz, sz, Fade(q->c, f));
    }
    for (int i = 0; i < MAX_RINGS; i++) {
        Ring *r = &rings[i];
        float t = (float)(now - r->t0);
        if (r->dur <= 0 || t < 0 || t > r->dur)
            continue;
        float f = t / r->dur, rad = r->r0 + (r->r1 - r->r0) * (1 - (1 - f) * (1 - f));
        Color c = Fade(r->col, 1 - f);
        for (int k = 0; k < 3; k++)
            DrawCircle3D((Vector3){r->c.x, r->c.y + 0.03f + k * 0.01f, r->c.z}, rad - k * 0.03f, (Vector3){1, 0, 0}, 90, c);
    }
    for (int i = 0; i < MAX_BEAMS; i++) {
        Beam *b = &beams[i];
        float t = (float)(now - b->t0);
        if (b->dur <= 0 || t < 0 || t > b->dur)
            continue;
        float f = t / b->dur;
        DrawLine3D(b->a, b->b, Fade(b->col, 1 - f));
        for (int k = 0; k < 4; k++) { /* 沿著光束跑的光點 */
            float u = fmodf(f * 2 + k * 0.25f, 1);
            Vector3 p = {b->a.x + (b->b.x - b->a.x) * u, b->a.y + (b->b.y - b->a.y) * u + 0.15f * sinf(u * PI),
                         b->a.z + (b->b.z - b->a.z) * u};
            DrawSphere(p, 0.05f, Fade(b->col, 1 - f * 0.5f));
        }
    }
}

static Vector3 tile_center(const GameState *g, int x, int y)
{
    return (Vector3){x + 0.5f, tile_top(g, x, y), y + 0.5f};
}

static Vector3 unit_center(const GameState *g, int i)
{
    return tile_center(g, g->units[i].x, g->units[i].y);
}

static void add_float(int unit, const char *t, Color c, double t0); /* 下面定義 */

static void shake(float amp, double delay)
{
    shake_t0 = GetTime() + delay;
    shake_amp = amp;
}

/* 看 session 的事件流有沒有新東西：每個事件配一個特效和音效 */
static unsigned fxq_seen = 0;
static void play_event_fx(Session *s)
{
    const GameState *g = &s->g;
    if (s->fxq_n - fxq_seen > SESSION_FXQ)
        fxq_seen = s->fxq_n - SESSION_FXQ; /* 落後太多（例如分頁在背景）就只播最近的 */
    int backlog = (int)(s->fxq_n - fxq_seen);
    for (; fxq_seen < s->fxq_n; fxq_seen++, backlog--) {
        const Event *e = &s->fxq[fxq_seen % SESSION_FXQ].ev;
        int skill = s->fxq[fxq_seen % SESSION_FXQ].skill;
        int ox = s->fxq[fxq_seen % SESSION_FXQ].ox, oy = s->fxq[fxq_seen % SESSION_FXQ].oy;
        unsigned died = s->fxq[fxq_seen % SESSION_FXQ].died;
        int quiet = backlog > 4; /* 一次補很多（重新整理、切回分頁）時不要全部一起響 */
        double later = 0;
        Vector3 up = {0, 0.45f, 0};
        switch (e->type) {
        case EV_ACTIVATE:
            if (!quiet)
                sfx_play(SFX_SELECT);
            ring(unit_center(g, e->unit), 0.15f, 0.55f, WHITE, 0.4f, 0);
            break;
        case EV_MOVE:
            if (!quiet)
                sfx_play(SFX_STEP);
            burst(tile_center(g, ox, oy), 6, (Color){200, 185, 150, 255}, 0.6f, 0.4f, 0.4f, 0.05f, 1.5f, 0);
            break;
        case EV_REACT:
            add_float(e->unit, "藉機攻擊！", (Color){255, 170, 90, 255}, GetTime());
            break;
        case EV_ATTACK: {
            int melee = e->kind == ATK_MELEE;
            later = DICE_ROLL_SEC;
            if (!quiet) {
                sfx_play(melee ? SFX_SWING : SFX_SHOOT);
                sfx_play(SFX_DICE);
                sfx_play_later(e->hit ? SFX_HIT : SFX_MISS, later);
            }
            lunge_t0[e->unit] = GetTime();
            lunge_to[e->unit] = e->target;
            if (e->hit)
                recoil_t0[e->target] = GetTime() + later;
            Vector3 t = Vector3Add(unit_center(g, e->target), up);
            if (e->hit && used_roll(g, e) == DICE_SIDES) /* 爆擊：畫面震一下 */
                shake(0.15f, later);
            if (e->hit) {
                burst(t, 14 + e->dmg * 2, (Color){255, 110, 50, 255}, 1.6f, 1.4f, 0.55f, 0.07f, 4, later);
                burst(t, 6, (Color){255, 230, 120, 255}, 0.8f, 1.8f, 0.4f, 0.05f, 3, later);
            } else {
                burst(t, 5, (Color){200, 200, 200, 255}, 1.2f, 0.5f, 0.35f, 0.04f, 2, later);
            }
            break;
        }
        case EV_SKILL: {
            /* 施放：施放者身上一圈光，範圍技能在目標格放一圈 */
            Color sc = SKILLS[skill].affects == 2 ? (Color){120, 255, 150, 255} : (Color){200, 130, 255, 255};
            if (skill == SK_FIRE_ARROW || skill == SK_BLAST || skill == SK_FIREBALL)
                sc = (Color){255, 140, 40, 255};
            if (skill == SK_MIASMA || skill == SK_VOMIT || skill == SK_POISON_RAIN)
                sc = (Color){130, 220, 70, 255};
            if (skill == SK_FROST)
                sc = (Color){150, 210, 255, 255};
            ring(unit_center(g, e->unit), 0.2f, 0.7f, sc, 0.5f, 0);
            if (SKILLS[skill].area != AREA_ONE && SKILLS[skill].target == TGT_TILE) {
                Vector3 c = tile_center(g, e->x, e->y);
                ring(c, 0.2f, 1.6f, sc, 0.6f, 0.1f);
                burst(Vector3Add(c, (Vector3){0, 0.3f, 0}), 30, sc, 1.6f, 1.6f, 0.7f, 0.08f, 3, 0.1f);
            }
            if (skill == SK_WARCRY || skill == SK_TAUNT || skill == SK_QUAKE || skill == SK_EXPLODE)
                ring(unit_center(g, e->unit), 0.2f, 2.5f, sc, 0.7f, 0);
            if (skill == SK_EXPLODE)
                shake(0.2f, 0);
            if (!quiet) {
                SfxId snd = SKILLS[skill].affects == 2 ? SFX_HEAL
                            : skill == SK_EXPLODE || skill == SK_BLAST || skill == SK_FIREBALL ? SFX_BOOM
                            : skill == SK_MIASMA || skill == SK_VOMIT || skill == SK_POISON_RAIN ? SFX_PLAGUE
                            : skill == SK_WARCRY || skill == SK_TAUNT || skill == SK_QUAKE ? SFX_SHOUT
                                                                                            : SFX_BUFF;
                sfx_play(snd);
            }
            break;
        }
        case EV_EFFECT: {
            Vector3 t = Vector3Add(unit_center(g, e->target), up);
            switch ((EffectKind)e->effect) {
            case EFF_HIT:
                later = DICE_ROLL_SEC;
                if (!quiet) {
                    sfx_play(SFX_DICE);
                    sfx_play_later(e->hit ? SFX_HIT : SFX_MISS, later);
                }
                if (e->hit) {
                    recoil_t0[e->target] = GetTime() + later;
                    burst(t, 14 + e->dmg * 2, (Color){255, 110, 50, 255}, 1.6f, 1.4f, 0.55f, 0.07f, 4, later);
                } else {
                    burst(t, 5, (Color){200, 200, 200, 255}, 1.2f, 0.5f, 0.35f, 0.04f, 2, later);
                }
                break;
            case EFF_DAMAGE: {
                char dm[16];
                snprintf(dm, sizeof(dm), e->amount >= 999 ? "淘汰！" : "-%d", e->amount);
                add_float(e->target, dm, (Color){255, 80, 70, 255}, GetTime() + 0.15);
                recoil_t0[e->target] = GetTime() + 0.15;
                burst(t, 10 + (e->amount > 20 ? 20 : e->amount), (Color){255, 120, 60, 255}, 1.2f, 1.2f, 0.5f, 0.07f, 4, 0.15);
                break;
            }
            case EFF_HEAL:
                if (s->last_caster >= 0 && s->last_caster != e->target) /* 浮字由 heal_serial 負責 */
                    beam(Vector3Add(unit_center(g, s->last_caster), up), t, (Color){120, 255, 150, 255}, 0.6f, 0);
                ring(unit_center(g, e->target), 0.2f, 0.7f, (Color){120, 255, 150, 255}, 0.7f, 0);
                burst(unit_center(g, e->target), 18, (Color){120, 255, 150, 255}, 0.35f, 0.3f, 1.0f, 0.06f, -1.2f, 0);
                break;
            case EFF_STATUS:
                if (e->amount) {
                    add_float(e->target, status_label((Status)e->aux), (Color){255, 220, 120, 255}, GetTime() + 0.25);
                    ring(unit_center(g, e->target), 0.15f, 0.6f, (Color){255, 220, 120, 255}, 0.5f, 0.2f);
                }
                break;
            case EFF_MOVE:
                burst(tile_center(g, ox, oy), 10, (Color){220, 205, 170, 255}, 1.0f, 0.8f, 0.5f, 0.06f, 3, 0);
                if (g->map.tiles[e->y][e->x] == TILE_RIVER) {
                    burst(tile_center(g, e->x, e->y), 30, (Color){120, 180, 255, 255}, 1.2f, 2.2f, 0.8f, 0.08f, 5, 0.2);
                    shake(0.2f, 0.2);
                }
                break;
            }
            break;
        }
        case EV_END_ACT:
        case EV_TIMEOUT:
            break;
        case EV_ROUND:
            if (!quiet)
                sfx_play(SFX_ROUND);
            break;
        case EV_GAME_OVER:
            sfx_play(e->winner_seat == s->seat ? SFX_WIN : e->winner_seat < 0 ? SFX_ROUND : SFX_LOSE);
            break;
        default:
            break;
        }
        for (int i = 0; i < NUM_UNITS; i++)
            if (died & (1u << i)) {
                Vector3 p = Vector3Add(unit_center(g, i), (Vector3){0, 0.3f, 0});
                burst(p, 26, (Color){90, 90, 100, 255}, 1.2f, 1.6f, 0.9f, 0.09f, 3, later);
                burst(p, 10, SEAT_COLOR[g->units[i].owner_seat], 1.0f, 1.8f, 0.8f, 0.07f, 3, later);
                if (!quiet)
                    sfx_play_later(SFX_DEATH, later + 0.05);
            }
    }
}

/* 持續的狀態特效：中毒冒綠泡、著火冒火星、被標記頭上有準星、強化腳下有金環、倒地腳下灰圈 */
static void draw_status3d(const GameState *g)
{
    float t = (float)GetTime();
    for (int i = 0; i < NUM_UNITS; i++) {
        const Unit *u = &g->units[i];
        if (!unit_alive(u))
            continue;
        Vector3 b = unit_base(g, i);
        if (u->st[ST_BURN])
            for (int k = 0; k < 4; k++) {
                float ph = fmodf(t * 1.2f + k / 4.0f, 1);
                float a = k * 1.6f + t * 2;
                Vector3 p = {b.x + 0.18f * cosf(a), b.y + 0.1f + ph * 0.7f, b.z + 0.18f * sinf(a)};
                DrawCube(p, 0.05f, 0.05f, 0.05f, Fade((Color){255, 140, 40, 255}, 1 - ph));
            }
        if (u->st[ST_PRONE])
            DrawCircle3D((Vector3){b.x, b.y + 0.03f, b.z}, 0.42f, (Vector3){1, 0, 0}, 90, (Color){170, 170, 170, 255});
        if (u->st[ST_WALL] || u->st[ST_GUARD]) {
            Color c = u->st[ST_WALL] ? (Color){120, 180, 255, 255} : (Color){255, 120, 90, 255};
            DrawCircle3D((Vector3){b.x, b.y + 0.05f, b.z}, 0.46f, (Vector3){1, 0, 0}, 90, c);
            DrawCircle3D((Vector3){b.x, b.y + 0.06f, b.z}, 0.43f, (Vector3){1, 0, 0}, 90, c);
        }
        if (u->st[ST_POISON])
            for (int k = 0; k < 3; k++) {
                float ph = fmodf(t * 0.6f + k / 3.0f, 1);
                float a = k * 2.1f + t;
                Vector3 p = {b.x + 0.22f * cosf(a), b.y + 0.15f + ph * 0.8f, b.z + 0.22f * sinf(a)};
                DrawSphere(p, 0.035f + 0.02f * (1 - ph), Fade((Color){120, 230, 80, 255}, 1 - ph));
            }
        if (u->st[ST_MARK]) {
            float h = b.y + 0.95f * UNIT_SCALE + 0.15f;
            Vector3 c = {b.x, h, b.z};
            DrawCircle3D(c, 0.22f, (Vector3){1, 0, 0}, 90, (Color){255, 150, 50, 255});
            for (int k = 0; k < 4; k++) {
                float a = t * 2 + k * PI / 2;
                Vector3 p0 = {c.x + 0.14f * cosf(a), h, c.z + 0.14f * sinf(a)};
                Vector3 p1 = {c.x + 0.3f * cosf(a), h, c.z + 0.3f * sinf(a)};
                DrawLine3D(p0, p1, (Color){255, 150, 50, 255});
            }
        }
        if (u->st[ST_BUFF] || u->st[ST_RALLY]) {
            float pulse = 0.36f + 0.04f * sinf(t * 5);
            DrawCircle3D((Vector3){b.x, b.y + 0.03f, b.z}, pulse, (Vector3){1, 0, 0}, 90, (Color){255, 210, 80, 255});
            DrawCircle3D((Vector3){b.x, b.y + 0.04f, b.z}, pulse - 0.04f, (Vector3){1, 0, 0}, 90, (Color){255, 210, 80, 255});
        }
    }
}

static void draw_fx3d(Session *s)
{
    if (s->fx_serial != fx_seen) {
        fx_seen = s->fx_serial;
        fx_time = GetTime();
        fx_from = s->fx_from;
        fx_to = s->fx_to;
        fx_hit = s->fx_hit;
        fx_melee = s->fx_melee;
        fx_a = unit_base(&s->g, fx_from);
        fx_b = (Vector3){s->g.units[fx_to].x + 0.5f, 0, s->g.units[fx_to].y + 0.5f};
        fx_b.y = tile_top(&s->g, s->g.units[fx_to].x, s->g.units[fx_to].y);
    }
    double t = GetTime() - fx_time;
    if (t > 0.5)
        return;
    Vector3 a = {fx_a.x, fx_a.y + 0.32f, fx_a.z}, b = {fx_b.x, fx_b.y + 0.32f, fx_b.z};
    if (fx_melee) {
        a = unit_base(&s->g, fx_from); /* 衝鋒時攻擊者是移動後的位置 */
        a.y += 0.32f;
    }
    Color c = fx_hit ? (Color){255, 230, 90, 255} : (Color){200, 200, 200, 255};
    float f = (float)(t / 0.5);
    if (!fx_melee) {
        DrawLine3D(a, b, Fade(c, 1 - f));
        Vector3 bullet = {a.x + (b.x - a.x) * fminf(1, f * 2), a.y + (b.y - a.y) * fminf(1, f * 2),
                          a.z + (b.z - a.z) * fminf(1, f * 2)};
        DrawSphere(bullet, 0.05f, c);
    }
    if (fx_hit && f > 0.3f) /* 命中：目標身上爆一下 */
        DrawSphere(b, 0.1f + 0.25f * f, Fade((Color){255, 140, 40, 255}, 1 - f));
}

/* 畫完 3D 之後，在螢幕上補 2D 的編號、血條、命中率 */
static const char *seat_name(const Session *s, int seat); /* 下面定義 */

static int panel_hover = -1; /* 滑鼠指到右側列表的哪一名 */

/* 滑鼠指著空的地形格：顯示地形名稱與效果（指著單位或據點時讓給它們的提示） */
static void draw_terrain_tip(Session *s)
{
    const GameState *g = &s->g;
    if (hover_x < 0 || unit_at(g, hover_x, hover_y) >= 0)
        return;
    const char *name, *l1, *l2;
    Color col;
    switch (g->map.tiles[hover_y][hover_x]) {
    case TILE_FOREST:
        name = "森林";
        l1 = "移動花 2 點";
        l2 = "掩體：射擊躲在這裡的單位時，射擊方劣勢（擲兩次取低）；近戰不受影響";
        col = (Color){110, 190, 100, 255};
        break;
    case TILE_MOUNTAIN:
        name = "山地";
        l1 = "移動花 3 點";
        l2 = "掩體：射擊躲在這裡的單位時，射擊方劣勢（擲兩次取低）；近戰不受影響";
        col = (Color){190, 160, 130, 255};
        break;
    case TILE_RIVER:
        name = "河流";
        l1 = "不能走，只能從渡口過河";
        l2 = "不擋射擊";
        col = (Color){100, 160, 230, 255};
        break;
    default:
        name = "平地";
        l1 = "移動花 1 點";
        l2 = "沒有掩體";
        col = (Color){220, 210, 180, 255};
        break;
    }
    float w = text_w(l2, 15);
    if (text_w(l1, 16) > w)
        w = text_w(l1, 16);
    w += 24;
    float h = 76;
    Vector2 m = GetMousePosition();
    float x = m.x + 18, y = m.y + 18;
    if (x + w > BOARD_X + VIEW_W)
        x = m.x - w - 12;
    if (y + h > BOARD_Y + VIEW_H)
        y = m.y - h - 12;
    DrawRectangleRounded((Rectangle){x, y, w, h}, 0.12f, 6, Fade((Color){14, 16, 22, 255}, 0.92f));
    DrawRectangleRoundedLinesEx((Rectangle){x, y, w, h}, 0.12f, 6, 1.5f, col);
    text(name, x + 12, y + 6, 19, col);
    text(l1, x + 12, y + 32, 16, TEXT);
    text(l2, x + 12, y + 53, 15, DIM);
}

static void draw_overlay2d(Session *s)
{
    GameState *g = &s->g;
    int hov = panel_hover >= 0 ? panel_hover : hover_x >= 0 ? unit_at(g, hover_x, hover_y) : -1;
    Vector2 hov_p = {-1000, -1000};
    static GameState pv; /* 移動預覽用的假想局面（放 static 免得每幀在堆疊上配一大塊） */
    int pv_act = preview_from(s, &pv);
    for (int i = 0; i < NUM_UNITS; i++) {
        Unit *u = &g->units[i];
        if (!unit_alive(u))
            continue;
        Vector3 b = unit_base(g, i);
        float lh = sprites_has(u->type) ? sprites_height(u->type) + 0.16f : vox_has(u->type) ? fminf(vox_height(u->type), 1.15f) + 0.12f : 0.95f * UNIT_SCALE;
        Vector2 p = GetWorldToScreenEx((Vector3){b.x, b.y + lh, b.z}, cam, VIEW_W, VIEW_H);
        p.x += BOARD_X;
        p.y += BOARD_Y;
        char label[16];
        snprintf(label, sizeof(label), "%s%d", unit_glyph(u->type), i);
        float w = text_w(label, 16);
        if (is_commander(u->type)) { /* 指揮官：名牌上方畫一頂金色皇冠 */
            float cy = p.y - 34, cx = p.x;
            Color gold = {255, 205, 60, 255};
            DrawRectangle((int)(cx - 11), (int)(cy + 4), 22, 6, gold);
            DrawTriangle((Vector2){cx - 11, cy + 4}, (Vector2){cx - 5, cy + 4}, (Vector2){cx - 11, cy - 6}, gold);
            DrawTriangle((Vector2){cx - 4, cy + 4}, (Vector2){cx + 4, cy + 4}, (Vector2){cx, cy - 8}, gold);
            DrawTriangle((Vector2){cx + 5, cy + 4}, (Vector2){cx + 11, cy + 4}, (Vector2){cx + 11, cy - 6}, gold);
        }
        if (i != hov) { /* 滑鼠指著的那名最後才畫，顯示完整名稱 */
            DrawRectangleRounded((Rectangle){p.x - w / 2 - 4, p.y - 20, w + 8, 18}, 0.4f, 4, Fade(BLACK, 0.55f));
            text(label, p.x - w / 2, p.y - 19, 16, u->owner_seat == s->seat ? WHITE : (Color){255, 200, 200, 255});
        } else {
            hov_p = p;
        }
        if (can_pick(s, i) && pick_pending < 0) { /* 頭上跳動的箭頭（選取後就不畫，比較清楚） */
            float bob = 4 * sinf((float)GetTime() * 6);
            Vector2 tip = {p.x, p.y - 26 + bob};
            DrawTriangle((Vector2){tip.x - 9, tip.y - 12}, tip, (Vector2){tip.x + 9, tip.y - 12},
                         (Color){120, 255, 150, 255});
        }
        int max = UNIT_STATS[u->type].max_hp;
        Rectangle bar = {p.x - 22, p.y, 44, 5};
        DrawRectangleRec(bar, (Color){30, 30, 30, 220});
        bar.width = 44 * (float)u->hp / (float)max;
        DrawRectangleRec(bar, u->hp * 3 > max ? (Color){90, 220, 90, 255} : (Color){240, 170, 40, 255});

        Color hc;
        int chance;
        if (is_target_hint(s, i, &hc, &chance) && chance >= 0) {
            /* 命中率加上傷害範圍，例如「命中72% 5~9」 */
            const UnitStats *ast = stats_of(&g->units[g->active_unit]);
            Dice d = ast->dmg;
            char pct[40];
            snprintf(pct, sizeof(pct), "命中%d%% %d~%d", chance, d.n + d.bonus, d.n * d.sides + d.bonus);
            float pw = text_w(pct, 18);
            DrawRectangleRounded((Rectangle){p.x - pw / 2 - 4, p.y + 8, pw + 8, 20}, 0.4f, 4, Fade(BLACK, 0.65f));
            text(pct, p.x - pw / 2, p.y + 9, 18, hc);
        } else if (pv_act >= 0 && seat_of_unit(i) != s->seat) {
            /* 移動預覽：從指著的那格打得到這名敵人 */
            const UnitStats *ast = stats_of(&pv.units[pv_act]);
            int dd = distance(pv.units[pv_act].x, pv.units[pv_act].y, u->x, u->y);
            AttackKind k = ast->range > 0 ? ATK_SHOOT : ATK_MELEE;
            if ((k == ATK_SHOOT && dd <= ast->range) || (k == ATK_MELEE && dd == 1)) {
                char pct[24];
                snprintf(pct, sizeof(pct), "可打 %d%%", hit_chance(&pv, pv_act, i, k));
                float pw = text_w(pct, 16);
                DrawRectangleRounded((Rectangle){p.x - pw / 2 - 4, p.y + 8, pw + 8, 18}, 0.4f, 4, Fade(BLACK, 0.6f));
                text(pct, p.x - pw / 2, p.y + 9, 16, (Color){150, 200, 255, 255});
            }
        }
    }
    if (hov >= 0 && unit_alive(&g->units[hov]) && hov_p.x > -1000) {
        /* 完整名稱、血量，用大一點的牌子蓋在最上面 */
        const Unit *u = &g->units[hov];
        char full[64];
        snprintf(full, sizeof(full), "%s%d %s  %d/%d", unit_glyph(u->type), hov, UNIT_STATS[u->type].label, u->hp,
                 UNIT_STATS[u->type].max_hp);
        float w = text_w(full, 18);
        Rectangle r = {hov_p.x - w / 2 - 8, hov_p.y - 26, w + 16, 24};
        DrawRectangleRounded(r, 0.4f, 6, Fade(BLACK, 0.85f));
        DrawRectangleRoundedLinesEx(r, 0.4f, 6, 1.5f, SEAT_COLOR[u->owner_seat]);
        text(full, hov_p.x - w / 2, hov_p.y - 23, 18, WHITE);
    }
}

/* ---- 擲骰動畫 ----
 * 每次攻擊：棋盤上方跳出面板，d20 先滾 0.55 秒再停在結果，接著顯示命中與傷害；
 * 目標頭上浮出 -傷害 或 MISS。治療浮出 +回復量。 */

#define DICE_SHOW_SEC 2.1
#define FLOAT_SEC 1.3

static int dice_seen = 0, heal_seen = 0;
static double dice_t0 = -10;
static struct {
    int from, to, hit, melee, charge, roll, roll2, need, dmg, mode;
} dice;

typedef struct {
    int unit;
    char text[16];
    Color color;
    double t0;
} FloatText;
static FloatText floats[8];
static int float_next = 0;

static void add_float(int unit, const char *t, Color c, double t0)
{
    FloatText *f = &floats[float_next++ % 8];
    f->unit = unit;
    snprintf(f->text, sizeof(f->text), "%s", t);
    f->color = c;
    f->t0 = t0;
}

static void check_new_dice(Session *s)
{
    double now = GetTime();
    if (s->fx_serial != dice_seen) {
        dice_seen = s->fx_serial;
        dice_t0 = now;
        dice.from = s->fx_from;
        dice.to = s->fx_to;
        dice.hit = s->fx_hit;
        dice.melee = s->fx_melee;
        dice.charge = s->fx_charge;
        dice.roll = s->fx_roll;
        dice.roll2 = s->fx_roll2;
        dice.need = s->fx_need;
        dice.dmg = s->fx_dmg;
        dice.mode = s->fx_mode;
        char t[16];
        int crit = dice.hit && (dice.roll2 ? (dice.mode > 0 ? (dice.roll > dice.roll2 ? dice.roll : dice.roll2)
                                                            : (dice.roll < dice.roll2 ? dice.roll : dice.roll2))
                                           : dice.roll) == DICE_SIDES;
        if (dice.hit)
            snprintf(t, sizeof(t), crit ? "-%d!!" : "-%d", dice.dmg);
        else
            snprintf(t, sizeof(t), "MISS");
        add_float(dice.to, t,
                  !dice.hit ? (Color){220, 220, 220, 255} : crit ? (Color){255, 220, 60, 255} : (Color){255, 80, 70, 255},
                  now + DICE_ROLL_SEC);
    }
    if (s->heal_serial != heal_seen) {
        heal_seen = s->heal_serial;
        char t[16];
        snprintf(t, sizeof(t), "+%d", s->heal_amount);
        add_float(s->heal_target, t, (Color){90, 235, 120, 255}, now);
    }
}

/* 一顆 d20：圓角方塊加上點數；dim 表示這顆沒被採用 */
static void draw_die(Vector2 c, int value, Color edge, int dim)
{
    Color face = dim ? (Color){60, 60, 66, 255} : (Color){245, 240, 225, 255};
    Rectangle r = {c.x - 26, c.y - 26, 52, 52};
    DrawRectangleRounded(r, 0.25f, 6, face);
    DrawRectangleRoundedLinesEx(r, 0.25f, 6, 3, dim ? (Color){100, 100, 110, 255} : edge);
    char n[8];
    snprintf(n, sizeof(n), "%d", value);
    float w = text_w(n, 30);
    text(n, c.x - w / 2, c.y - 16, 30, dim ? (Color){130, 130, 140, 255} : (Color){30, 30, 36, 255});
    if (dim) /* 沒採用的打叉 */
        DrawLineEx((Vector2){c.x - 22, c.y - 22}, (Vector2){c.x + 22, c.y + 22}, 3, (Color){200, 80, 80, 255});
}

static void draw_dice_panel(Session *s)
{
    double t = GetTime() - dice_t0;
    if (t > DICE_SHOW_SEC)
        return;
    GameState *g = &s->g;
    float alpha = t > DICE_SHOW_SEC - 0.3 ? (float)((DICE_SHOW_SEC - t) / 0.3) : 1.0f;
    int rolling = t < DICE_ROLL_SEC;

    /* 放在棋盤右下角：那裡通常是空的，不會蓋住單位和浮動數字 */
    float w = 360, h = 136, x = BOARD_X + VIEW_W - w - 10, y = BOARD_Y + VIEW_H - h - 10;
    DrawRectangleRounded((Rectangle){x, y, w, h}, 0.12f, 8, Fade((Color){18, 20, 26, 255}, 0.88f * alpha));
    DrawRectangleRoundedLinesEx((Rectangle){x, y, w, h}, 0.12f, 8, 2,
                                Fade(SEAT_COLOR[seat_of_unit(dice.from)], alpha));

    char head[96];
    const Unit *a = &g->units[dice.from], *d = &g->units[dice.to];
    const char *verb = dice.charge ? "衝鋒" : dice.melee ? "近戰" : "射擊";
    snprintf(head, sizeof(head), "%s%d %s %s → %s%d %s", unit_glyph(a->type), dice.from, UNIT_STATS[a->type].label,
             verb, unit_glyph(d->type), dice.to, UNIT_STATS[d->type].label);
    text(head, x + 14, y + 10, 18, Fade(TEXT, alpha));

    /* 滾動中：每 0.05 秒換一個亂數；停下來後顯示真正的點數 */
    int spin = (int)(GetTime() * 20);
    int r1 = rolling ? 1 + (spin * 7 + 3) % DICE_SIDES : dice.roll;
    int r2 = rolling ? 1 + (spin * 13 + 11) % DICE_SIDES : dice.roll2;
    int two = dice.roll2 > 0;
    int used = !two ? 1 : dice.mode > 0 ? (dice.roll >= dice.roll2 ? 1 : 2) : (dice.roll <= dice.roll2 ? 1 : 2);
    int use_v = !two ? dice.roll : used == 1 ? dice.roll : dice.roll2;
    int crit = dice.hit && use_v == DICE_SIDES;
    /* 結果的顏色：沒中灰、命中橘、爆擊金 */
    Color fc = !dice.hit ? (Color){170, 170, 180, 255} : crit ? (Color){255, 215, 60, 255} : (Color){255, 170, 70, 255};
    Color edge = rolling ? (Color){200, 200, 210, 255} : fc;

    float dy = y + 72;
    draw_die((Vector2){x + 52, dy}, r1, edge, !rolling && two && used != 1);
    if (two)
        draw_die((Vector2){x + 122, dy}, r2, edge, !rolling && used != 2);
    float tx = x + (two ? 168 : 98);
    char need[48];
    snprintf(need, sizeof(need), "需要 ≥ %d", dice.need);
    text(need, tx, dy - 30, 20, Fade(DIM, alpha));
    if (two)
        text(dice.mode > 0 ? "優勢：取高" : "劣勢：取低", tx, dy - 6, 17,
             Fade(dice.mode > 0 ? (Color){120, 220, 140, 255} : (Color){240, 150, 90, 255}, alpha));

    if (!rolling) {
        char res[48];
        if (!dice.hit)
            snprintf(res, sizeof(res), "沒中");
        else if (crit)
            snprintf(res, sizeof(res), "爆擊！ %d 傷害", dice.dmg);
        else
            snprintf(res, sizeof(res), "命中！ %d 傷害", dice.dmg);
        text(res, tx, dy + 18, 28, Fade(fc, alpha));
    }
}

static void draw_floats(Session *s)
{
    double now = GetTime();
    for (int i = 0; i < 8; i++) {
        FloatText *f = &floats[i];
        double t = now - f->t0;
        if (t < 0 || t > FLOAT_SEC || !f->text[0])
            continue;
        Vector3 b = unit_base(&s->g, f->unit);
        Vector2 p = GetWorldToScreenEx((Vector3){b.x, b.y + 1.0f * UNIT_SCALE, b.z}, cam, VIEW_W, VIEW_H);
        p.x += BOARD_X;
        p.y += BOARD_Y - 26 - (float)(t / FLOAT_SEC) * 44;
        float alpha = t > FLOAT_SEC - 0.4 ? (float)((FLOAT_SEC - t) / 0.4) : 1.0f;
        float size = t < 0.15 ? 26 + (float)(0.15 - t) * 80 : 26; /* 剛出現時大一點再縮回來 */
        float w = text_w(f->text, size);
        text(f->text, p.x - w / 2 + 2, p.y + 2, size, Fade(BLACK, 0.6f * alpha)); /* 陰影 */
        text(f->text, p.x - w / 2, p.y, size, Fade(f->color, alpha));
    }
}

static void draw_board(Session *s, int flash)
{
    GameState *g = &s->g;
    float dt = GetFrameTime();
    update_camera(s, dt);
    animate_units(g, dt);
    pick_tile(g);

    DrawRectangle(BOARD_X, BOARD_Y, VIEW_W, VIEW_H, (Color){34, 38, 46, 255});
    BeginMode3D(cam);
    /* 只畫在左邊的棋盤區域，投影照這個區域的比例重設 */
    rlDrawRenderBatchActive();
    float k = g_scale;
    rlViewport((int)(BOARD_X * k), (int)(GetScreenHeight() - (BOARD_Y + VIEW_H) * k), (int)(VIEW_W * k), (int)(VIEW_H * k));
    rlMatrixMode(RL_PROJECTION);
    rlLoadIdentity();
    double top = cam.fovy / 2.0, right = top * VIEW_W / (double)VIEW_H;
    rlOrtho(-right, right, -top, top, 0.01, 1000.0);
    rlMatrixMode(RL_MODELVIEW);
    rlDisableBackfaceCulling();

    draw_terrain(g);
    for (int i = 0; i < NUM_UNITS; i++)
        if (unit_alive(&g->units[i]))
            draw_unit3d(s, i, flash && i == s->last_shot_target);
    draw_fx3d(s);
    play_event_fx(s);
    draw_effects3d();
    draw_status3d(g);
    draw_hints3d(s);

    rlEnableBackfaceCulling();
    rlDrawRenderBatchActive();
    EndMode3D();
    rlViewport(0, 0, GetScreenWidth(), GetScreenHeight());
    apply_scale();

    draw_overlay2d(s);
    check_new_dice(s);
    draw_floats(s);
    draw_dice_panel(s);
    draw_round_banner(s);
    draw_terrain_tip(s);
    text("WASD 平移  右鍵拖曳旋轉  滾輪縮放  R 重設", BOARD_X + 8, BOARD_Y + VIEW_H - 24, 16, DIM);
}

static const char *seat_name(const Session *s, int seat)
{
    if (seat == s->seat)
        return s->name;
    return s->opponent[0] ? s->opponent : "對手";
}

/* 上方：左邊回合數，中間記分板（分數大字、各自預估這回合 +幾），右邊倒數與輪到誰 */
static void draw_top_bar(Session *s)
{
    char buf[160];
    GameState *g = &s->g;
    if (s->phase != PH_PLAYING && s->phase != PH_OVER && s->phase != PH_RECONNECTING) {
        text("戰棋", BOARD_X, 14, 34, TEXT);
        return;
    }
    snprintf(buf, sizeof(buf), "第 %d / %d 回合", g->round > MAX_ROUNDS ? MAX_ROUNDS : g->round, MAX_ROUNDS);
    text(buf, BOARD_X, 18, 24, TEXT);

    float cx = BOARD_X + VIEW_W / 2.0f, bw = 150, bh = 52, by = 6;
    for (int seat = 0; seat < NUM_SEATS; seat++) {
        float bx = seat == 0 ? cx - bw - 18 : cx + 18;
        Color c = SEAT_COLOR[seat];
        DrawRectangleRounded((Rectangle){bx, by, bw, bh}, 0.25f, 6, ColorBrightness(c, -0.35f));
        DrawRectangleRoundedLinesEx((Rectangle){bx, by, bw, bh}, 0.25f, 6, 2, c);
        char sc[8];
        snprintf(sc, sizeof(sc), "%d", total_score(g, seat));
        float sw = text_w(sc, 40);
        const char *nm = seat_name(s, seat);
        char sub[48];
        if (s->phase == PH_OVER)
            snprintf(sub, sizeof(sub), "%s", nm);
        else
        {
            /* 斬首模式顯示指揮官的血量；殲滅模式顯示剩幾人 */
            int c = commander_of(g, seat), alive = 0;
            for (int i = seat * UNITS_PER_SEAT; i < (seat + 1) * UNITS_PER_SEAT; i++)
                alive += unit_alive(&g->units[i]);
            if (g->mode == MODE_DECAP && c >= 0)
                snprintf(sub, sizeof(sub), "%s · 指揮官 %d/%d", nm, unit_alive(&g->units[c]) ? g->units[c].hp : 0,
                         UNIT_STATS[g->units[c].type].max_hp);
            else
                snprintf(sub, sizeof(sub), "%s · 剩 %d 人", nm, alive);
        }
        /* 藍方分數靠右、紅方靠左，兩個大數字面對面 */
        if (seat == 0) {
            text(sc, bx + bw - sw - 12, by + 4, 40, WHITE);
            text(sub, bx + 10, by + 30, 15, (Color){210, 220, 240, 255});
        } else {
            text(sc, bx + 12, by + 4, 40, WHITE);
            text(sub, bx + bw - text_w(sub, 15) - 10, by + 30, 15, (Color){240, 215, 215, 255});
        }
    }
    text(":", cx - text_w(":", 36) / 2, by + 6, 36, TEXT);

    const char *turn = s->phase == PH_OVER          ? "對局結束"
                       : s->phase == PH_RECONNECTING ? "重新連線中"
                       : session_my_turn(s)          ? "輪到你"
                                                     : "對手行動中";
    Color tc = s->phase == PH_PLAYING && session_my_turn(s) ? (Color){120, 230, 140, 255} : DIM;
    float w = text_w(turn, 24);
    text(turn, BOARD_X + VIEW_W - w, 18, 24, tc);
    int left = session_time_left(s);
    if (left >= 0) {
        char t[32];
        snprintf(t, sizeof(t), "剩 %d 秒", left);
        Color lc = left <= 10 ? (Color){255, 90, 90, 255} : TEXT;
        text(t, BOARD_X + VIEW_W - w - text_w(t, 24) - 18, 18, 24, lc);
    }
}

/* 回合結算的橫幅：畫面中央停 2.5 秒 */
static int round_seen = 0;
static double round_t0 = -10;

static void draw_round_banner(Session *s)
{
    if (s->round_serial != round_seen) {
        round_seen = s->round_serial;
        round_t0 = GetTime();
    }
    double t = GetTime() - round_t0;
    if (t > 2.6)
        return;
    float alpha = t < 0.2 ? (float)(t / 0.2) : t > 2.2 ? (float)((2.6 - t) / 0.4) : 1.0f;
    float w = 520, h = 140, x = BOARD_X + VIEW_W / 2.0f - w / 2, y = BOARD_Y + VIEW_H / 2.0f - h / 2;
    DrawRectangleRounded((Rectangle){x, y, w, h}, 0.15f, 8, Fade((Color){14, 16, 22, 255}, 0.92f * alpha));
    DrawRectangleRoundedLinesEx((Rectangle){x, y, w, h}, 0.15f, 8, 2, Fade((Color){255, 220, 80, 255}, alpha));
    char head[48];
    snprintf(head, sizeof(head), "第 %d 回合結算", s->round_done);
    text(head, x + w / 2 - text_w(head, 26) / 2, y + 12, 26, Fade((Color){255, 220, 80, 255}, alpha));
    for (int seat = 0; seat < NUM_SEATS; seat++) {
        char line[64];
        snprintf(line, sizeof(line), "%s  擊殺分 %d", seat_name(s, seat), total_score(&s->g, seat));
        float lx = seat == 0 ? x + 30 : x + w / 2 + 20;
        DrawRectangle((int)lx, (int)(y + 66), 14, 34, Fade(SEAT_COLOR[seat], alpha));
        text(line, lx + 24, y + 68, 26, Fade(TEXT, alpha));
    }
    const char *hint = s->g.round > MAX_ROUNDS ? "對局結束"
                       : s->g.mode == MODE_DECAP ? "斬首：殺掉對方指揮官（頭上有皇冠）就贏；6 回合後比擊殺分"
                                                 : "殲滅：把對方全滅就贏；6 回合後比擊殺分";
    text(hint, x + w / 2 - text_w(hint, 15) / 2, y + h - 26, 15, Fade(DIM, alpha));
}

/* 自動換行地畫一段文字，回傳用掉的高度 */
static float draw_wrapped(const char *str, float x, float y, float maxw, float size, Color c)
{
    char line[256];
    size_t ln = 0;
    float h = 0;
    const unsigned char *p = (const unsigned char *)str;
    while (*p) {
        int len = p[0] < 0x80 ? 1 : p[0] < 0xE0 ? 2 : p[0] < 0xF0 ? 3 : 4;
        if (ln + (size_t)len >= sizeof(line))
            break;
        memcpy(line + ln, p, (size_t)len);
        line[ln + len] = '\0';
        if (text_w(line, size) > maxw && ln > 0) { /* 放不下：先畫前面的，這個字換到下一行 */
            line[ln] = '\0';
            text(line, x, y + h, size, c);
            h += size + 4;
            ln = 0;
            continue;
        }
        ln += (size_t)len;
        p += len;
    }
    if (ln > 0) {
        line[ln] = '\0';
        text(line, x, y + h, size, c);
        h += size + 4;
    }
    return h;
}


/* 單位卡：數值、能力說明、陣營特性、目前狀態 */
/* 小標籤（圓角底色＋文字），回傳寬度 */
static float chip(const char *str, float x, float y, int size, Color bg, Color fg)
{
    float w = text_w(str, size) + 12;
    DrawRectangleRounded((Rectangle){x, y, w, size + 6.0f}, 0.5f, 6, bg);
    text(str, x + 6, y + 2, size, fg);
    return w;
}

/* 骰子的範圍，例如 1d6+3 → 「4~9」（字型沒有破折號） */
static void dice_range(Dice d, char *out, size_t sz)
{
    snprintf(out, sz, "%d~%d", d.n + d.bonus, d.n * d.sides + d.bonus);
}

#define CARD_H 336

/* 單位卡：名稱與血條 → 四格數值 → 射擊／近戰 → 能力 → 目前狀態 → 陣營特性 */
static void draw_unit_card(Session *s, int i, float x, float y, float w)
{
    GameState *g = &s->g;
    const Unit *u = &g->units[i];
    const UnitStats *st = stats_of(u);
    Color side = SEAT_COLOR[u->owner_seat];
    char buf[160];
    const Color LABEL = {150, 158, 175, 255};
    float y0 = y;

    DrawRectangleRounded((Rectangle){x - 8, y - 8, w + 16, CARD_H}, 0.05f, 6, (Color){30, 34, 44, 255});
    DrawRectangleRoundedLinesEx((Rectangle){x - 8, y - 8, w + 16, CARD_H}, 0.05f, 6, 1.5f, side);
    DrawRectangle((int)x - 8, (int)y - 2, 4, 30, side); /* 左邊的陣營色條 */

    /* 名稱、精英／雜兵 */
    snprintf(buf, sizeof(buf), "%s%d  %s", unit_glyph(u->type), i, st->label);
    text(buf, x + 2, y - 2, 22, TEXT);
    const char *rank = is_commander(u->type) ? "指揮官" : st->ctrl >= 2 ? "精英" : st->ctrl == 1 ? "雜兵" : "消耗品";
    chip(rank, x + w - text_w(rank, 14) - 12, y + 2, 14, Fade(side, 0.45f), TEXT);
    y += 30;

    /* 血條 */
    int hp = unit_alive(u) ? u->hp : 0;
    Rectangle bar = {x, y, w, 16};
    DrawRectangleRounded(bar, 0.4f, 4, (Color){18, 20, 26, 255});
    if (hp > 0) {
        Rectangle fill = bar;
        fill.width = w * (float)hp / (float)st->max_hp;
        Color hc = hp * 3 > st->max_hp ? (Color){80, 200, 100, 255} : (Color){230, 150, 40, 255};
        DrawRectangleRounded(fill, 0.4f, 4, hc);
    }
    snprintf(buf, sizeof(buf), unit_alive(u) ? "血量 %d / %d" : "陣亡（%d / %d）", hp, st->max_hp);
    text(buf, x + w / 2 - text_w(buf, 14) / 2, y + 1, 14, WHITE);
    y += 24;

    /* 四格數值 */
    const char *names[4] = {"移動", "射程", "護甲 AC", "擊殺分"};
    int vals[4] = {st->move, st->range, st->ac, KILL_VALUE[u->type]};
    float bw = (w - 18) / 4;
    for (int k = 0; k < 4; k++) {
        float bx = x + k * (bw + 6);
        DrawRectangleRounded((Rectangle){bx, y, bw, 44}, 0.15f, 4, (Color){42, 47, 60, 255});
        if (k == 1 && st->range == 0)
            snprintf(buf, sizeof(buf), "無");
        else
            snprintf(buf, sizeof(buf), "%d", vals[k]);
        text(buf, bx + bw / 2 - text_w(buf, 22) / 2, y + 2, 22, TEXT);
        text(names[k], bx + bw / 2 - text_w(names[k], 13) / 2, y + 26, 13, LABEL);
    }
    y += 52;

    /* 基本攻擊：命中加值（d20 + 加值 ≥ 目標 AC）、傷害範圍 */
    char rng[16];
    if (st->range > 0) {
        dice_range(st->dmg, rng, sizeof(rng));
        text("射擊", x, y, 16, LABEL);
        snprintf(buf, sizeof(buf), "命中 +%d  傷害 %s", st->atk, rng);
        text(buf, x + 40, y, 16, TEXT);
        y += 21;
        snprintf(buf, sizeof(buf), "超過射程一半（%d 格以上）或目標在掩體裡：劣勢", st->range / 2 + 1);
        text(buf, x + 40, y, 14, DIM);
    } else {
        dice_range(st->dmg, rng, sizeof(rng));
        text("近戰", x, y, 16, LABEL);
        snprintf(buf, sizeof(buf), "命中 +%d  傷害 %s", st->atk, rng);
        text(buf, x + 40, y, 16, TEXT);
        y += 21;
        text("只能打相鄰的敵人", x + 40, y, 14, DIM);
    }
    y += 26;

    /* 定位一句話，接著兩個技能（名稱標籤＋冷卻＋說明） */
    y += draw_wrapped(UNIT_DESC[u->type], x, y, w, 14, (Color){210, 210, 210, 255});
    y += 4;
    for (int k = 0; k < SKILL_SLOTS; k++) {
        SkillId id = unit_skill(u, k);
        if (id == SK_NONE)
            continue;
        float cw = chip(SKILLS[id].label, x, y, 15, u->cd[k] ? (Color){70, 74, 86, 255} : (Color){150, 110, 30, 255}, WHITE);
        char cdtxt[64];
        if (u->cd[k])
            snprintf(cdtxt, sizeof(cdtxt), "冷卻中，還要 %d 回合", u->cd[k]);
        else
            snprintf(cdtxt, sizeof(cdtxt), "可用（用完冷卻 %d 回合）", SKILLS[id].cooldown);
        text(cdtxt, x + cw + 8, y + 3, 13, LABEL);
        y += 24;
        y += draw_wrapped(SKILLS[id].desc, x, y, w, 14, (Color){255, 225, 150, 255});
        y += 2;
    }
    y += 4;

    /* 目前狀態 */
    float cx = x;
    if (!unit_alive(u))
        cx += chip("陣亡", cx, y, 14, (Color){90, 90, 90, 255}, WHITE) + 6;
    for (int k = 0; k < ST_COUNT; k++) {
        if (!u->st[k] || cx > x + w - 60)
            continue;
        char sl[32];
        if (k == ST_BURN || k == ST_POISON || k == ST_SLOW)
            snprintf(sl, sizeof(sl), "%s %d", status_label((Status)k), u->st[k]);
        else
            snprintf(sl, sizeof(sl), "%s", status_label((Status)k));
        Color bc = k == ST_POISON ? (Color){60, 130, 60, 255} : k == ST_BURN ? (Color){170, 80, 30, 255}
                   : k == ST_WALL || k == ST_GUARD || k == ST_BUFF || k == ST_RALLY ? (Color){60, 90, 150, 255}
                                                                                   : (Color){120, 70, 70, 255};
        cx += chip(sl, cx, y, 14, bc, WHITE) + 6;
    }
    if (u->done && unit_alive(u))
        cx += chip("已行動", cx, y, 14, (Color){70, 74, 86, 255}, TEXT) + 6;
    if (cx > x)
        y += 24;

    /* 陣營特性放最下面，字小一點 */
    float left = y0 + CARD_H - 14 - y;
    if (left > 16)
        draw_wrapped(FACTION_DESC[g->faction[u->owner_seat]], x, y, w, 13, DIM);
}

static void draw_panel(Session *s)
{
    float x = PANEL_X, y = BOARD_Y, w = WIN_W - PANEL_X - 20;
    char buf[128];
    GameState *g = &s->g;

    snprintf(buf, sizeof(buf), "%s  [%s]", s->name, session_phase_name(s->phase));
    text(buf, x, y, 22, TEXT);
    y += 30;
    if (s->room_id > 0) {
        snprintf(buf, sizeof(buf), "房間 %d · 席位 %d（%s）· 對手 %s", s->room_id, s->seat, s->seat == 0 ? "藍" : "紅",
                 s->opponent[0] ? s->opponent : "（等待中）");
        text(buf, x, y, 16, DIM);
        y += 24;
    }

    if (s->phase == PH_PLAYING || s->phase == PH_OVER || s->phase == PH_RECONNECTING) {
        Vector2 mp = GetMousePosition();
        panel_hover = -1;
        for (int seat = 0; seat < NUM_SEATS; seat++) {
            char fh[64];
            snprintf(fh, sizeof(fh), "%s%s", FACTIONS[g->faction[seat]].label, seat == s->seat ? "（你）" : "");
            text(fh, x, y, 16, SEAT_COLOR[seat]);
            y += 19;
            /* 兩欄：名稱和血量；已行動的變暗，感染、被標記用小字標出 */
            int col = 0;
            float cw = w / 2;
            for (int i = seat * UNITS_PER_SEAT; i < (seat + 1) * UNITS_PER_SEAT; i++) {
                Unit *u = &g->units[i];
                if (!u->present)
                    continue; /* 人少的陣營後面是空位 */
                const UnitStats *st = &UNIT_STATS[u->type];
                float rx = x + col * cw;
                Rectangle row = {rx, y, cw - 4, 18};
                if (CheckCollisionPointRec(mp, row)) {
                    panel_hover = i;
                    DrawRectangleRec(row, (Color){50, 56, 70, 255});
                }
                int alive = unit_alive(u);
                if (alive)
                    snprintf(buf, sizeof(buf), "%s%d %s %d/%d", unit_glyph(u->type), i, st->label, u->hp, st->max_hp);
                else
                    snprintf(buf, sizeof(buf), "%s%d %s 陣亡", unit_glyph(u->type), i, st->label);
                DrawRectangle((int)rx, (int)y + 5, 8, 8, alive ? SEAT_COLOR[seat] : (Color){80, 80, 80, 255});
                text(buf, rx + 12, y, 15, !alive ? (Color){95, 98, 108, 255} : u->done ? DIM : TEXT);
                float tx = rx + 12 + text_w(buf, 15) + 4;
                if (alive && u->st[ST_POISON]) {
                    text("毒", tx, y, 14, (Color){110, 220, 110, 255});
                    tx += text_w("毒", 14) + 2;
                }
                if (alive && u->st[ST_BURN]) {
                    text("火", tx, y, 14, (Color){255, 150, 60, 255});
                    tx += text_w("火", 14) + 2;
                }
                if (alive && u->st[ST_MARK])
                    text("標", tx, y, 14, (Color){255, 160, 60, 255});
                if (++col == 2) {
                    col = 0;
                    y += 18;
                }
            }
            if (col)
                y += 18;
            y += 4;
        }

        /* 單位卡：滑鼠指到的（棋盤或列表）→ 選取中的 → 啟動中的 */
        int card = panel_hover;
        if (card < 0 && hover_x >= 0)
            card = unit_at(g, hover_x, hover_y);
        if (card < 0)
            card = pick_pending;
        if (card < 0)
            card = g->active_unit;
        y += 12;
        if (card >= 0 && g->units[card].present) {
            draw_unit_card(s, card, x + 8, y, w - 16);
        } else {
            text("把滑鼠移到單位上，看它的數值與能力", x, y + 4, 15, DIM);
        }
        y += CARD_H + 2;
        if (g->active_unit >= 0) {
            snprintf(buf, sizeof(buf), "啟動中：%s%d %s，還能走 %d，%s", unit_glyph(g->units[g->active_unit].type),
                     g->active_unit, UNIT_STATS[g->units[g->active_unit].type].label, g->move_left,
                     g->acted ? "動作用掉了" : "還有一個動作");
            text(buf, x, y, 17, (Color){255, 220, 80, 255});
            y += 22;
        } else if (pick_pending >= 0) {
            snprintf(buf, sizeof(buf), "再點一次 %s%d（或按空白鍵）啟動", unit_glyph(g->units[pick_pending].type),
                     pick_pending);
            text(buf, x, y, 17, (Color){120, 255, 150, 255});
            y += 22;
        } else if (s->phase == PH_PLAYING && g->quota > 1) {
            /* 人多的一方一輪可以連動多人 */
            snprintf(buf, sizeof(buf), "%s這一輪還可以連動 %d 人", g->turn_seat == s->seat ? "你" : "對手", g->quota);
            text(buf, x, y, 17, (Color){150, 200, 255, 255});
            y += 22;
        }
        for (int i = 0; i < s->log_n && i < 3; i++) {
            text(s->log[i], x, y, 15, i == 0 ? TEXT : DIM);
            y += 18;
        }
    }

    /* 狀態列 */
    text(s->status, BOARD_X, WIN_H - 28, 20, (Color){250, 210, 120, 255});
}

/* ---- 各階段的操作 ---- */

static char room_input[8] = "";

static void lobby_ui(Session *s)
{
    float cx = BOARD_X + VIEW_W / 2.0f;
    text("1v1 線上小隊戰術", cx - text_w("1v1 線上小隊戰術", 28) / 2, BOARD_Y + 60, 28, TEXT);
    if (button("開房間（等人加入）", (Rectangle){cx - 120, BOARD_Y + 120, 240, 52}, s->phase == PH_LOBBY))
        session_create_room(s);
    if (button("對電腦", (Rectangle){cx - 120, BOARD_Y + 184, 240, 52}, s->phase == PH_LOBBY))
        session_create_ai_room(s);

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

    Rectangle box = {cx - 120, BOARD_Y + 268, 120, 52};
    DrawRectangleRounded(box, 0.2f, 6, (Color){50, 52, 60, 255});
    text(room_input[0] ? room_input : "房號", box.x + 14, box.y + 14, 24, room_input[0] ? TEXT : DIM);
    int can_join = s->phase == PH_LOBBY && room_input[0];
    if (button("加入", (Rectangle){cx + 10, BOARD_Y + 268, 110, 52}, can_join) ||
        (can_join && IsKeyPressed(KEY_ENTER)))
        session_join_room(s, atoi(room_input));

    /* 等人加入的房間：直接點就能加入（中文輸入法開著時打不了數字） */
    float ly = BOARD_Y + 350;
    text("等待中的房間", cx - 120, ly, 20, TEXT);
    if (s->room_n == 0)
        text("目前沒有，開一間等朋友加入吧", cx - 120, ly + 32, 17, DIM);
    for (int i = 0; i < s->room_n; i++) {
        char label[64];
        snprintf(label, sizeof(label), "房間 %d ・ %s ・ 加入", s->room_ids[i], s->room_host[i]);
        if (button(label, (Rectangle){cx - 120, ly + 32 + i * 58.0f, 240, 50}, s->phase == PH_LOBBY))
            session_join_room(s, s->room_ids[i]);
    }
}

static void room_ui(Session *s)
{
    float cx = BOARD_X + VIEW_W / 2.0f;
    char buf[96];
    snprintf(buf, sizeof(buf), "房號 %d", s->room_id);
    text(buf, cx - text_w(buf, 36) / 2, BOARD_Y + 20, 36, TEXT);
    const char *who = s->opponent[0] ? s->opponent : "等待對手加入…";
    text(who, cx - text_w(who, 22) / 2, BOARD_Y + 70, 22, DIM);

    /* 選模式：兩個按鈕，任一方都可以改 */
    static const char *mode_desc[MODE_COUNT] = {"殺掉對方指揮官就贏", "把對方全滅才贏"};
    for (int md = 0; md < MODE_COUNT; md++) {
        Rectangle r = {cx - 230 + md * 236.0f, BOARD_Y + 102, 224, 48};
        if (s->mode == (GameMode)md)
            DrawRectangleRounded((Rectangle){r.x - 3, r.y - 3, r.width + 6, r.height + 6}, 0.3f, 6,
                                 (Color){255, 220, 80, 255});
        if (button("", r, !s->ready_sent))
            session_pick_mode(s, (GameMode)md);
        text(mode_label((GameMode)md), r.x + 14, r.y + 4, 21, TEXT);
        text(mode_desc[md], r.x + 14, r.y + 28, 14, (Color){200, 210, 230, 255});
    }

    /* 選陣營：四個按鈕，選中的有金框；按準備之前都可以換 */
    static const char *desc[FACTION_COUNT] = {
        "4 人・精英：聖甲減傷、每人一個技能",
        "5 人・高護甲：盾衛擋路、符文元素",
        "8 人・人海：圍毆提高命中",
        "6 人・消耗：感染（受傷 +2）、刺客處決",
    };
    text("選擇陣營", cx - text_w("選擇陣營", 20) / 2, BOARD_Y + 160, 20, TEXT);
    for (int f = 0; f < FACTION_COUNT; f++) {
        Rectangle r = {cx - 230, BOARD_Y + 188 + f * 58.0f, 460, 52};
        int mine = s->seat >= 0 && s->faction[s->seat] == (Faction)f;
        if (mine)
            DrawRectangleRounded((Rectangle){r.x - 3, r.y - 3, r.width + 6, r.height + 6}, 0.3f, 6,
                                 (Color){255, 220, 80, 255});
        if (button("", r, !s->ready_sent))
            session_pick_faction(s, (Faction)f);
        text(FACTIONS[f].label, r.x + 16, r.y + 6, 22, TEXT);
        text(desc[f], r.x + 16, r.y + 32, 15, (Color){200, 210, 230, 255});
    }
    if (s->opponent[0]) {
        int opp = s->seat == 0 ? 1 : 0;
        snprintf(buf, sizeof(buf), "對手的陣營：%s", FACTIONS[s->faction[opp]].label);
        text(buf, cx - text_w(buf, 18) / 2, BOARD_Y + 424, 18, DIM);
    }
    if (button(s->ready_sent ? "已準備" : "準備", (Rectangle){cx - 110, BOARD_Y + 452, 220, 46}, !s->ready_sent))
        session_ready(s);
    if (button("離開", (Rectangle){cx - 110, BOARD_Y + 506, 220, 38}, 1))
        session_leave(s);
}

/* 動作列：移動 / 射擊 / 近戰 / 技能 / 結束 / 投降，也可以按 1–4、E */
/* 啟動中的隊員現在能不能做這種動作（用來把按鈕變灰） */
static int action_available(Session *s, ActMode m)
{
    GameState *g = &s->g;
    int me = g->active_unit, seat = s->seat;
    if (!session_can_act(s))
        return 0;
    const Unit *u = &g->units[me];
    switch (m) {
    case MODE_MOVE: /* 可以穿過隊友，所以鄰格被擋住也不一定走不動：整張圖掃一次 */
        for (int y = 0; y < MAP_H; y++)
            for (int x = 0; x < MAP_W; x++)
                if (validate_move(g, seat, me, x, y) == OK)
                    return 1;
        return 0;
    case MODE_ATTACK:
        for (int t = 0; t < NUM_UNITS; t++)
            if ((stats_of(u)->range > 0 ? validate_shoot(g, seat, me, t) : validate_melee(g, seat, me, t)) == OK)
                return 1;
        return 0;
    case MODE_SKILL1:
    case MODE_SKILL2: { /* 有任何一格是合法目標就算能用 */
        int slot = m == MODE_SKILL1 ? 0 : 1;
        for (int y = 0; y < MAP_H; y++)
            for (int x = 0; x < MAP_W; x++)
                if (validate_skill(g, seat, me, slot, x, y) == OK)
                    return 1;
        return 0;
    }
    }
    return 0;
}

static void action_bar(Session *s)
{
    GameState *g = &s->g;
    int can = session_can_act(s);
    if (g->active_unit != mode_unit) {
        mode_unit = g->active_unit;
        mode = MODE_MOVE;
    }
    if (can && !action_available(s, mode)) { /* 目前的模式不能用了（例如打完一下）：換到第一個能用的 */
        for (int i = 0; i < 4; i++)
            if (action_available(s, (ActMode)i)) {
                mode = (ActMode)i;
                break;
            }
    }

    float x = BOARD_X, y = BOARD_Y + VIEW_H + 12, w = 112, h = 40, gap = 8;
    const Unit *u = can ? &g->units[g->active_unit] : NULL;
    char labels[4][40];
    snprintf(labels[0], sizeof(labels[0]), "移動 1");
    snprintf(labels[1], sizeof(labels[1]), "攻擊 2");
    for (int k = 0; k < SKILL_SLOTS; k++) {
        SkillId id = u ? unit_skill(u, k) : SK_NONE;
        if (id == SK_NONE)
            snprintf(labels[2 + k], sizeof(labels[2 + k]), "技能 %d", 3 + k);
        else if (u->cd[k] > 0)
            snprintf(labels[2 + k], sizeof(labels[2 + k]), "%s（%d）", SKILLS[id].label, u->cd[k]);
        else
            snprintf(labels[2 + k], sizeof(labels[2 + k]), "%s %d", SKILLS[id].label, 3 + k);
    }

    for (int i = 0; i < 4; i++) {
        Rectangle r = {x + i * (w + gap), y, w, h};
        if (can && (int)mode == i && action_available(s, (ActMode)i))
            DrawRectangleRounded((Rectangle){r.x - 3, r.y - 3, r.width + 6, r.height + 6}, 0.3f, 6,
                                 (Color){255, 220, 80, 255});
        int ok = action_available(s, (ActMode)i); /* 做不了的動作變灰、不能按 */
        if (button(labels[i], r, ok) || (ok && IsKeyPressed(KEY_ONE + i))) {
            mode = (ActMode)i;
            int slot = mode_slot();
            /* 對自己施放的技能不用選目標，按下去就送 */
            if (slot >= 0 && SKILLS[unit_skill(u, slot)].target == TGT_SELF) {
                session_skill(s, slot, u->x, u->y);
                mode = MODE_MOVE;
            }
        }
        /* 滑鼠指著技能按鈕：在按鈕上方顯示說明 */
        if (u && i >= 2 && CheckCollisionPointRec(GetMousePosition(), r)) {
            SkillId id = unit_skill(u, i - 2);
            if (id != SK_NONE) {
                char tip[200];
                snprintf(tip, sizeof(tip), "%s（冷卻 %d 回合）：%s", SKILLS[id].label, SKILLS[id].cooldown,
                         SKILLS[id].desc);
                float tw = text_w(tip, 16);
                DrawRectangleRounded((Rectangle){x, y - 34, tw + 20, 28}, 0.3f, 6, Fade((Color){14, 16, 22, 255}, 0.95f));
                text(tip, x + 10, y - 29, 16, TEXT);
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

    if (!session_my_turn(s) || g->active_unit != -1)
        pick_pending = -1; /* 不是選人的時候就清掉選取 */
    else if (pick_pending >= 0 && (IsKeyPressed(KEY_SPACE) || IsKeyPressed(KEY_ENTER))) {
        session_activate(s, pick_pending);
        pick_pending = -1;
        return;
    }
    if (!session_my_turn(s) || !IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
        return;
    if (hover_x < 0)
        return; /* 滑鼠不在棋盤上 */
    int x = hover_x, y = hover_y;
    int who = unit_at(g, x, y);

    if (g->active_unit == -1) {
        if (who >= 0 && who == pick_pending) {
            session_activate(s, who); /* 第二次點同一名：確認 */
            pick_pending = -1;
        } else if (who >= 0 && validate_activate(g, s->seat, who) == OK) {
            pick_pending = who; /* 第一次點：只選取 */
        } else {
            pick_pending = -1;
        }
        return;
    }
    switch (mode) {
    case MODE_MOVE:
        session_move(s, x, y);
        break;
    case MODE_ATTACK:
        if (stats_of(&g->units[g->active_unit])->range > 0)
            session_shoot(s, who);
        else
            session_melee(s, who);
        break;
    case MODE_SKILL1:
    case MODE_SKILL2:
        session_skill(s, mode_slot(), x, y);
        break;
    }
}

static void over_ui(Session *s)
{
    float cx = BOARD_X + VIEW_W / 2.0f;
    DrawRectangle(BOARD_X, BOARD_Y + VIEW_H / 2 - 70, VIEW_W, 140, (Color){0, 0, 0, 170});
    const char *msg = s->g.winner_seat < 0 ? "平手" : s->g.winner_seat == s->seat ? "你贏了" : "你輸了";
    text(msg, cx - text_w(msg, 48) / 2, BOARD_Y + VIEW_H / 2.0f - 56, 48, TEXT);
    if (button("回大廳", (Rectangle){cx - 90, BOARD_Y + VIEW_H / 2.0f + 8, 180, 46}, 1))
        session_leave(s);
}

/* ---- 主迴圈：拆成初始化、每一幀、收尾，網頁版由瀏覽器每一幀呼叫 gui_frame ---- */

/* 畫面縮放：版面一律用 WIN_W × WIN_H 的邏輯座標排，畫的時候整個乘上 g_scale。
 * 網頁版依視窗大小和螢幕縮放（devicePixelRatio）用實際的像素數畫，不然瀏覽器會把小畫布拉大，看起來很糊。
 * 桌面版維持 1。g_scale 宣告在檔案開頭。 */

static void update_scale(void)
{
#ifdef PLATFORM_WEB
    static double last_fit = 1, last_dpr = 1;
    double dpr = emscripten_get_device_pixel_ratio();
    double fx = emscripten_run_script_int("window.innerWidth") / (double)WIN_W;
    double fy = (emscripten_run_script_int("window.innerHeight") - 30) / (double)WIN_H; /* 留一行給下面的說明文字 */
    double fit = fx < fy ? fx : fy;
    if (fit < 0.4)
        fit = 0.4;
    if (fabs(fit - last_fit) < 0.005 && fabs(dpr - last_dpr) < 0.005)
        return;
    last_fit = fit;
    last_dpr = dpr;
    double k = fit * dpr;
    if (k > 4)
        k = 4;
    g_scale = (float)k;
    SetWindowSize((int)(WIN_W * k + 0.5), (int)(WIN_H * k + 0.5));
    /* 畫布的像素數是 k 倍，但在頁面上只佔 fit 倍的 CSS 大小 */
    emscripten_set_element_css_size("#canvas", WIN_W * fit, WIN_H * fit);
    SetMouseScale(1.0f / g_scale, 1.0f / g_scale); /* 滑鼠座標換回邏輯座標 */
#endif
}

static const char *g_shot_path;
static int frames_playing, frames_total, frames_reconnecting;
static int shot_done, shot_wait = -1; /* 條件成立後再等幾幀才拍，讓新出現的字先載入 */

int gui_init(const char *shot_path, const char *font_path)
{
    SetConfigFlags(FLAG_MSAA_4X_HINT);
    SetTraceLogLevel(LOG_WARNING);
#ifndef PLATFORM_WEB
    /* raylib 5.5 在開不了視窗時不會停下來，會在 OpenGL 初始化時當掉，所以先自己檢查 */
    if (!getenv("DISPLAY") && !getenv("WAYLAND_DISPLAY")) {
        fprintf(stderr, "開不了視窗：這台機器沒有可用的螢幕（沒有 DISPLAY）。可以改用文字版 ./bin/client\n");
        return -1;
    }
#endif
    InitWindow(WIN_W, WIN_H, "warchess");
    if (!IsWindowReady()) {
        fprintf(stderr, "開不了視窗：這台機器沒有可用的螢幕。可以改用文字版 ./bin/client\n");
        return -1;
    }
#ifndef PLATFORM_WEB
    SetTargetFPS(60); /* 網頁版的節奏由瀏覽器決定 */
#endif
    load_fonts(font_path);
    sfx_init();
    vox_init(SEAT_COLOR);
    sprites_init(SEAT_COLOR);
    /* 先把固定會用到的中文載進來，少一點第一幀的缺字 */
    note_glyphs("戰棋第回合比分輪到你對手行動中局結束房間席位藍紅突擊狙血射程已動陣亡啟剩點開始移射命沒結束，：（）");
    reload_font();
    g_shot_path = shot_path;
    return 0;
}

/* ---- 模型展示 ---- */
static int gallery = 0;

void gui_set_gallery(int on)
{
    gallery = on;
}

/* 每個有體素模型的兵種排成兩排（藍、紅），慢慢轉；用透視相機放大看 */
static void draw_gallery(void)
{
    int types[UNIT_TYPE_COUNT], n = 0;
    for (int t = 0; t < UNIT_TYPE_COUNT; t++)
        if (vox_has((UnitType)t) || sprites_has((UnitType)t))
            types[n++] = t;
    text("模型展示：前排藍隊、後排紅隊，自動旋轉", 24, 18, 24, TEXT);
    if (n == 0)
        return;
    float spacing = 1.25f;
    float width = (n - 1) * spacing;
    Camera3D c = {0};
    c.position = (Vector3){width / 2, 2.0f, 3.0f + n * 0.65f};
    c.target = (Vector3){width / 2, 0.45f, 0};
    c.up = (Vector3){0, 1, 0};
    c.fovy = 34;
    c.projection = CAMERA_PERSPECTIVE;
    BeginMode3D(c);
    rlDisableBackfaceCulling();
    float yaw = (float)GetTime() * 35;
    for (int k = 0; k < n; k++)
        for (int seat = 0; seat < NUM_SEATS; seat++) {
            Vector3 p = {k * spacing, 0, seat == 0 ? 0.7f : -1.0f};
            DrawCylinder(p, 0.36f, 0.38f, 0.035f, 24, ColorBrightness(SEAT_COLOR[seat], -0.2f));
            p.y += 0.035f;
            if (sprites_has((UnitType)types[k]))
                sprites_draw((UnitType)types[k], seat, c, p, yaw + seat * 180, sprites_height((UnitType)types[k]), WHITE);
            else
                vox_draw((UnitType)types[k], seat, p, yaw + seat * 180, 1.0f, WHITE);
        }
    rlEnableBackfaceCulling();
    EndMode3D();
    for (int k = 0; k < n; k++) {
        Vector2 sp = GetWorldToScreen((Vector3){k * spacing, -0.15f, 0.9f}, c);
        const char *nm = UNIT_STATS[types[k]].label;
        text(nm, sp.x - text_w(nm, 22) / 2, sp.y, 22, TEXT);
    }
}

/* 輪到你時叮一聲；剩 10 秒內每秒滴一下 */
static void turn_sounds(Session *s)
{
    static int was_my_turn = 0, last_left = -1;
    int mine = s->phase == PH_PLAYING && session_my_turn(s);
    if (mine && !was_my_turn)
        sfx_play(SFX_TURN);
    was_my_turn = mine;
    int left = session_time_left(s);
    if (session_my_turn(s) && s->phase == PH_PLAYING && left >= 0 && left <= 10 && left != last_left && left > 0)
        sfx_play(SFX_TICK);
    last_left = left;
}

/* 右上角的音效開關；也可以按 M */
static void mute_button(void)
{
    Rectangle r = {WIN_W - 112, 12, 96, 30};
    Vector2 m = GetMousePosition();
    int hover = CheckCollisionPointRec(m, r);
    if ((hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) || IsKeyPressed(KEY_M))
        sfx_toggle_mute();
    DrawRectangleRounded(r, 0.3f, 6, hover ? (Color){70, 76, 92, 255} : (Color){46, 50, 62, 255});
    const char *label = sfx_muted() ? "音效：關 M" : "音效：開 M";
    text(label, r.x + r.width / 2 - text_w(label, 15) / 2, r.y + 6, 15, sfx_muted() ? DIM : TEXT);
}

int gui_frame(App *a)
{
    Session *s = &a->s;
    app_pump(a);
    frames_total++;
    if (s->phase == PH_PLAYING)
        frames_playing++;
    if (s->phase == PH_RECONNECTING)
        frames_reconnecting++;

    update_scale();
    sfx_update();
    turn_sounds(s);
    BeginDrawing();
    ClearBackground(BG);
    apply_scale();
    if (gallery) {
        draw_gallery();
        EndDrawing();
        reload_font(); /* 新出現的中文字要補進字型 */
        return 1;
    }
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
    case PH_RECONNECTING: {
        draw_board(s, 0);
        float cx = BOARD_X + VIEW_W / 2.0f;
        DrawRectangle(BOARD_X, BOARD_Y + VIEW_H / 2 - 50, VIEW_W, 100, (Color){0, 0, 0, 170});
        const char *msg = "連線中斷，重新連線中…";
        text(msg, cx - text_w(msg, 34) / 2, BOARD_Y + VIEW_H / 2.0f - 20, 34, TEXT);
        break;
    }
    }
    draw_panel(s);
    mute_button();
    EndDrawing();
    reload_font();

    /* 測試用截圖：開戰一段時間後、對局結束、重連中 1 秒後；一直沒開戰就在 4 秒時拍 */
    if (g_shot_path && !shot_done &&
        (frames_playing >= 150 || s->phase == PH_OVER || frames_reconnecting >= 60 ||
         (frames_playing == 0 && frames_total >= 240)) &&
        shot_wait < 0)
        shot_wait = 10;
    if (shot_wait > 0)
        shot_wait--;
    if (g_shot_path && !shot_done && shot_wait == 0) {
        Image img = LoadImageFromScreen();
        ExportImage(img, g_shot_path);
        UnloadImage(img);
        shot_done = 1;
        a->quit = 1;
    }
    return !WindowShouldClose() && !a->quit;
}

void gui_close(void)
{
    sfx_close();
    vox_close();
    sprites_close();
    if (cjk_ok)
        UnloadFont(cjk);
    if (latin_ok)
        UnloadFont(latin);
    CloseWindow();
}

int gui_run(App *a, const char *shot_path, const char *font_path)
{
    if (gui_init(shot_path, font_path) != 0)
        return 1;
    while (gui_frame(a))
        ;
    gui_close();
    return a->s.phase == PH_CLOSED ? 1 : 0;
}
