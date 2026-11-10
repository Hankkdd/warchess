#include "sprites.h"

#include <math.h>
#include <raymath.h>
#include <rlgl.h>
#include <stdio.h>
#include <string.h>

/* 圖的順序：從正面（south）開始順時針 */
static const char *DIR_NAME[8] = {"south", "south-east", "east", "north-east", "north", "north-west", "west", "south-west"};

static const char *SPRITE_DIR[UNIT_TYPE_COUNT] = {
    [U_GS_WARBOSS] = "gs_warboss", [U_GS_AXE] = "gs_axe", [U_GS_TROLL] = "gs_troll",
    [U_GS_GOBLIN] = "gs_goblin", [U_GS_SPEAR] = "gs_spear", [U_GS_SHAMAN] = "gs_shaman",
    [U_PL_HULK] = "pl_hulk", [U_PL_PRIEST] = "pl_priest", [U_PL_BANNER] = "pl_banner",
    [U_PL_ASSASSIN] = "pl_assassin", [U_PL_ARCHER] = "pl_archer", [U_PL_LEECH] = "pl_leech",
    [U_SWORDSMAN] = "kg_swordsman", [U_LONGBOW] = "kg_longbow", [U_PRIEST] = "kg_priest", [U_RANGER] = "kg_ranger",
    [U_DW_SHIELD] = "dw_shield",   [U_DW_CAPTAIN] = "dw_captain",     [U_DW_GUNNER] = "dw_gunner",
    [U_DW_RUNESMITH] = "dw_crossbow", [U_DW_BERSERKER] = "dw_berserker",
};

typedef struct {
    int ok;
    Texture2D tex[NUM_SEATS][8];
    int w, h;       /* 圖的大小（像素） */
    int top, feet;  /* 角色在圖裡最上面、最下面的那一列（看正面那張） */
} UnitSprites;

static UnitSprites spr[UNIT_TYPE_COUNT];
static Shader cutout;
static int shader_ok = 0;

#ifdef PLATFORM_WEB
static const char *CUTOUT_FS = "#version 100\n"
                               "precision mediump float;\n"
                               "varying vec2 fragTexCoord; varying vec4 fragColor;\n"
                               "uniform sampler2D texture0; uniform vec4 colDiffuse;\n"
                               "void main() { vec4 c = texture2D(texture0, fragTexCoord) * colDiffuse * fragColor;\n"
                               "  if (c.a < 0.5) discard; gl_FragColor = c; }\n";
#else
static const char *CUTOUT_FS = "#version 330\n"
                               "in vec2 fragTexCoord; in vec4 fragColor;\n"
                               "uniform sampler2D texture0; uniform vec4 colDiffuse;\n"
                               "out vec4 finalColor;\n"
                               "void main() { vec4 c = texture(texture0, fragTexCoord) * colDiffuse * fragColor;\n"
                               "  if (c.a < 0.5) discard; finalColor = c; }\n";
#endif

/* 洋紅色（色相大約 285°–335°、夠鮮豔）換成隊伍色，保留原本的明暗 */
static void recolor(Image *img, Color team)
{
    Color *px = (Color *)img->data;
    for (int i = 0; i < img->width * img->height; i++) {
        Color c = px[i];
        if (c.a < 128)
            continue;
        Vector3 hsv = ColorToHSV(c);
        if (hsv.x < 285 || hsv.x > 335 || hsv.y < 0.35f || hsv.z < 0.2f)
            continue;
        float k = hsv.z * 1.1f;
        px[i] = (Color){(unsigned char)fminf(255, team.r * k), (unsigned char)fminf(255, team.g * k),
                        (unsigned char)fminf(255, team.b * k), c.a};
    }
}

void sprites_init(const Color team[NUM_SEATS])
{
    cutout = LoadShaderFromMemory(NULL, CUTOUT_FS);
    shader_ok = IsShaderValid(cutout);
    for (int t = 0; t < UNIT_TYPE_COUNT; t++) {
        if (!SPRITE_DIR[t])
            continue;
        UnitSprites *s = &spr[t];
        int ok = 1;
        for (int d = 0; d < 8 && ok; d++) {
            char path[256];
            snprintf(path, sizeof(path), "assets/sprites/%s/%s.png", SPRITE_DIR[t], DIR_NAME[d]);
            Image img = LoadImage(path);
            if (!img.data) {
                ok = 0;
                break;
            }
            ImageFormat(&img, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
            if (d == 0) { /* 正面那張：量角色的上下範圍，用來決定大小和腳的位置 */
                s->w = img.width;
                s->h = img.height;
                s->top = img.height;
                s->feet = 0;
                Color *px = (Color *)img.data;
                for (int y = 0; y < img.height; y++)
                    for (int x = 0; x < img.width; x++)
                        if (px[y * img.width + x].a >= 128) {
                            if (y < s->top)
                                s->top = y;
                            if (y > s->feet)
                                s->feet = y;
                        }
            }
            for (int seat = 0; seat < NUM_SEATS; seat++) {
                Image copy = ImageCopy(img);
                recolor(&copy, team[seat]);
                s->tex[seat][d] = LoadTextureFromImage(copy);
                SetTextureFilter(s->tex[seat][d], TEXTURE_FILTER_POINT); /* 像素圖不要模糊 */
                UnloadImage(copy);
            }
            UnloadImage(img);
        }
        s->ok = ok && s->feet > s->top;
    }
}

void sprites_close(void)
{
    for (int t = 0; t < UNIT_TYPE_COUNT; t++)
        if (spr[t].ok)
            for (int seat = 0; seat < NUM_SEATS; seat++)
                for (int d = 0; d < 8; d++)
                    UnloadTexture(spr[t].tex[seat][d]);
    memset(spr, 0, sizeof(spr));
    if (shader_ok)
        UnloadShader(cutout);
    shader_ok = 0;
}

float sprites_height(UnitType t)
{
    switch (t) {
    case U_DW_SHIELD: case U_DW_CAPTAIN: case U_DW_GUNNER: case U_DW_RUNESMITH: case U_DW_BERSERKER:
        return 0.74f; /* 矮人比較矮 */
    case U_PL_HULK:
        return 1.05f; /* 腫脹的大殭屍 */
    case U_GS_WARBOSS:
        return 1.0f;
    case U_GS_TROLL:
        return 1.15f;
    case U_GS_GOBLIN:
        return 0.52f;
    case U_PL_BANNER:
        return 0.8f;
    default:
        return 0.9f;
    }
}

int sprites_has(UnitType t)
{
    return t >= 0 && t < UNIT_TYPE_COUNT && spr[t].ok;
}

void sprites_draw(UnitType t, int seat, Camera3D cam, Vector3 base, float yaw, float height, Color tint)
{
    if (!sprites_has(t))
        return;
    const UnitSprites *s = &spr[t];
    /* 鏡頭的右方和上方：立牌整片面向鏡頭 */
    Vector3 fwd = Vector3Normalize(Vector3Subtract(cam.target, cam.position));
    Vector3 right = Vector3Normalize(Vector3CrossProduct(fwd, (Vector3){0, 1, 0}));
    Vector3 up = Vector3CrossProduct(right, fwd);
    /* 挑方向：單位面向投影到「朝鏡頭」和「畫面右方」兩個軸上 */
    Vector3 face = {cosf(yaw * DEG2RAD), 0, -sinf(yaw * DEG2RAD)};
    Vector3 to_cam = Vector3Normalize((Vector3){-fwd.x, 0, -fwd.z});
    Vector3 right_flat = Vector3Normalize((Vector3){right.x, 0, right.z});
    float a = atan2f(Vector3DotProduct(face, right_flat), Vector3DotProduct(face, to_cam)) * RAD2DEG;
    int dir = ((int)lroundf(a / 45.0f) % 8 + 8) % 8;
    Texture2D tex = s->tex[seat][dir];

    /* 大小：角色（不是整張圖）的高度對到 height；腳底對齊 base */
    float per_px = height / (float)(s->feet - s->top + 1);
    float w = s->w * per_px, h = s->h * per_px;
    float below = (s->h - 1 - s->feet) * per_px; /* 腳下面多出來的空白 */
    Vector3 bl = Vector3Subtract(Vector3Subtract(base, Vector3Scale(right, w / 2)), Vector3Scale(up, below));
    Vector3 br = Vector3Add(bl, Vector3Scale(right, w));
    Vector3 tl = Vector3Add(bl, Vector3Scale(up, h));
    Vector3 tr = Vector3Add(br, Vector3Scale(up, h));

    if (shader_ok)
        BeginShaderMode(cutout);
    rlSetTexture(tex.id);
    rlBegin(RL_QUADS);
    rlColor4ub(tint.r, tint.g, tint.b, tint.a);
    rlTexCoord2f(0, 1);
    rlVertex3f(bl.x, bl.y, bl.z);
    rlTexCoord2f(1, 1);
    rlVertex3f(br.x, br.y, br.z);
    rlTexCoord2f(1, 0);
    rlVertex3f(tr.x, tr.y, tr.z);
    rlTexCoord2f(0, 0);
    rlVertex3f(tl.x, tl.y, tl.z);
    rlEnd();
    rlSetTexture(0);
    if (shader_ok)
        EndShaderMode();
}
