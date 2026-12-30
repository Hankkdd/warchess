#include "voxel.h"

#include <math.h>
#include <raymath.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* ---- 調色盤 ----
 * 0 是空；TEAM／TEAM_D 建網格時換成該隊的顏色 */
enum {
    EMPTY = 0,
    TEAM,
    TEAM_D,
    SKIN_G,   /* 獸人綠 */
    SKIN_GD,
    SKIN_T,   /* 巨魔灰綠 */
    SKIN_TD,
    SKIN_GOB, /* 哥布林黃綠 */
    LEATHER,
    LEATHER_D,
    WOOD,
    METAL,
    METAL_D,
    BONE,
    EYE,      /* 紅眼睛 */
    GLOW_G,   /* 發光的綠 */
    FUSE,     /* 引信的火 */
    BLACK_,
    PAL_N
};

static const Color PAL[PAL_N] = {
    [SKIN_G] = {96, 156, 64, 255},   [SKIN_GD] = {66, 116, 44, 255},  [SKIN_T] = {118, 140, 112, 255},
    [SKIN_TD] = {88, 106, 84, 255},  [SKIN_GOB] = {150, 176, 70, 255}, [LEATHER] = {116, 80, 48, 255},
    [LEATHER_D] = {82, 56, 34, 255}, [WOOD] = {132, 94, 56, 255},     [METAL] = {170, 172, 182, 255},
    [METAL_D] = {110, 112, 122, 255}, [BONE] = {232, 222, 188, 255},  [EYE] = {255, 60, 40, 255},
    [GLOW_G] = {150, 255, 120, 255}, [FUSE] = {255, 210, 60, 255},    [BLACK_] = {30, 30, 34, 255},
};

/* ---- 捏模型用的格子 ----
 * x：-CX..CX（前後，+x 是正面），y：0..GY-1（往上），z：-CZ..CZ（左右，+z 是右手邊） */
#define CX 13
#define CZ 13
#define GX (2 * CX + 1)
#define GZ (2 * CZ + 1)
#define GY 36
#define VOX 0.042f /* 一格的邊長（世界座標）；一般人型大約 20 格高 */

static uint8_t G[GX][GY][GZ];

static void put(int x, int y, int z, uint8_t c)
{
    if (x < -CX || x > CX || z < -CZ || z > CZ || y < 0 || y >= GY)
        return;
    G[x + CX][y][z + CZ] = c;
}

/* 填一個長方體（範圍含頭尾） */
static void box(int x0, int x1, int y0, int y1, int z0, int z1, uint8_t c)
{
    for (int x = x0; x <= x1; x++)
        for (int y = y0; y <= y1; y++)
            for (int z = z0; z <= z1; z++)
                put(x, y, z, c);
}

/* 左右對稱地填（z 取正負兩邊），手腳、耳朵用 */
static void box2(int x0, int x1, int y0, int y1, int z0, int z1, uint8_t c)
{
    box(x0, x1, y0, y1, z0, z1, c);
    box(x0, x1, y0, y1, -z1, -z0, c);
}

/* 斜的桿子：從 (x0,y0) 到 (x1,y1)，在 z 平面上，粗 1 格 */
static void pole(int x0, int y0, int x1, int y1, int z, uint8_t c)
{
    int n = abs(x1 - x0) > abs(y1 - y0) ? abs(x1 - x0) : abs(y1 - y0);
    for (int k = 0; k <= n; k++) {
        float u = n ? (float)k / n : 0;
        put((int)lroundf(x0 + (x1 - x0) * u), (int)lroundf(y0 + (y1 - y0) * u), z, c);
    }
}

/* ---- 綠皮戰幫 ---- */

/* 獸人的身體：前傾、肩膀寬、手臂長。h 是整體大小的調整（0 = 一般斧手） */
static void orc_body(int h, uint8_t skin, uint8_t skin_d)
{
    int leg = 4 + h / 2, torso = 6 + h, sw = 3 + h / 2;
    box2(-1, 0, 1, leg, 1, 2, LEATHER_D);                       /* 腿 */
    box2(-1, 1, 0, 0, 1, 2, BLACK_);                            /* 腳 */
    box(-2, 1, leg, leg + 2, -sw + 1, sw - 1, TEAM);            /* 腰布 */
    box(2, 2, leg - 2, leg + 1, -1, 1, TEAM_D);                 /* 前面垂下的布 */
    box(-2, 1, leg + 2, leg + 2, -sw + 1, sw - 1, LEATHER);     /* 皮帶 */
    box(-2, 1, leg + 3, leg + torso - 3, -sw + 1, sw - 1, skin); /* 下半身軀 */
    box(-1, 2, leg + torso - 3, leg + torso, -sw, sw, skin);    /* 往前凸的上半身 */
    box(2, 2, leg + 3, leg + torso - 3, -1, 1, skin_d);         /* 肚子的陰影 */
    box2(-1, 1, leg + torso - 1, leg + torso + 1, sw, sw + 1, TEAM); /* 肩甲 */
    box2(-1, 0, leg + 1, leg + torso - 2, sw + 1, sw + 1, skin);     /* 手臂（垂得很低） */
    box2(0, 1, leg, leg + 1, sw + 1, sw + 1, skin_d);                /* 手 */
    /* 頭：往前探 */
    int hy = leg + torso;
    box(1, 4, hy, hy + 3, -2, 2, skin);
    box(4, 4, hy, hy, -1, 1, skin_d);                           /* 下巴 */
    put(5, hy + 1, -1, BONE);                                   /* 獠牙 */
    put(5, hy + 1, 1, BONE);
    put(4, hy + 2, -1, EYE);
    put(4, hy + 2, 1, EYE);
    box2(1, 2, hy + 2, hy + 3, 3, 3, skin);                     /* 尖耳朵 */
}

static void build_gs_axe(void)
{
    orc_body(0, SKIN_G, SKIN_GD);
    /* 右手的大砍刀 */
    box(1, 1, 4, 12, 5, 5, WOOD);
    box(2, 5, 9, 13, 5, 5, METAL);
    box(5, 5, 9, 13, 5, 5, METAL_D);
}

static void build_gs_warboss(void)
{
    orc_body(4, SKIN_G, SKIN_GD);
    int hy = 6 + 10; /* leg + torso */
    box(0, 5, hy + 3, hy + 4, -3, 3, METAL);       /* 頭盔 */
    box(1, 1, hy + 5, hy + 5, -2, 2, METAL_D);
    box2(1, 1, hy + 4, hy + 7, 4, 4, BONE);         /* 牛角 */
    box2(1, 1, hy + 7, hy + 8, 3, 3, BONE);
    box2(-1, 1, hy, hy + 2, 5, 7, TEAM);            /* 更大的肩甲 */
    box2(0, 0, hy + 3, hy + 3, 6, 6, METAL);        /* 肩甲上的尖刺 */
    /* 背上的旗：竿子加隊伍色的旗面 */
    box(-3, -3, 6, 33, 0, 0, WOOD);
    box(-3, -3, 25, 32, 1, 7, TEAM);
    box(-3, -3, 27, 29, 3, 5, BONE);                /* 旗上的骷髏記號 */
    /* 巨大的雙手砍刀 */
    box(2, 2, 5, 16, 7, 7, WOOD);
    box(3, 7, 12, 19, 7, 7, METAL);
    box(7, 7, 12, 19, 7, 7, METAL_D);
}

static void build_gs_troll(void)
{
    /* 巨魔：很高、灰綠色、手臂垂到地上、頭小 */
    box2(-2, 0, 0, 7, 2, 3, SKIN_TD);              /* 粗腿 */
    box2(-2, 2, 0, 0, 2, 3, SKIN_TD);
    box(-3, 2, 7, 9, -4, 4, TEAM);                 /* 腰布 */
    box(3, 3, 5, 9, -2, 2, TEAM_D);
    box(-3, 2, 10, 16, -4, 4, SKIN_T);             /* 肚子 */
    box(-2, 4, 16, 22, -5, 5, SKIN_T);             /* 很寬的上身 */
    box(4, 4, 11, 16, -2, 2, SKIN_TD);
    box2(-1, 2, 2, 21, 6, 7, SKIN_T);              /* 手臂 */
    box2(0, 3, 0, 2, 6, 7, SKIN_TD);               /* 拳頭 */
    box(3, 6, 21, 24, -2, 2, SKIN_T);              /* 小小的頭，往前凸 */
    put(6, 23, -1, EYE);
    put(6, 23, 1, EYE);
    put(7, 21, -1, BONE);
    put(7, 21, 1, BONE);
    box(-1, 1, 23, 25, -1, 1, SKIN_TD);            /* 駝背 */
    /* 右手握著往前斜舉的木棒，前端比較粗 */
    pole(2, 2, 7, 12, 8, WOOD);
    pole(2, 2, 7, 12, 9, WOOD);
    box(6, 9, 11, 15, 8, 9, LEATHER_D);
    put(10, 13, 8, BONE); /* 棒子上的釘子 */
    put(7, 16, 9, BONE);
}

static void build_gs_goblin(void)
{
    /* 哥布林：很小、大耳朵、背著炸藥桶 */
    box2(0, 0, 0, 2, 1, 1, LEATHER_D);
    box(-1, 1, 3, 6, -1, 1, TEAM);                 /* 小衣服 */
    box(0, 2, 6, 9, -1, 1, SKIN_GOB);              /* 頭 */
    box2(0, 1, 8, 8, 2, 4, SKIN_GOB);              /* 大耳朵 */
    put(2, 8, -1, EYE);
    put(2, 8, 1, EYE);
    box2(0, 1, 3, 5, 2, 2, SKIN_GOB);              /* 手 */
    /* 背上的炸藥桶 */
    box(-5, -2, 3, 9, -2, 2, LEATHER);
    box(-5, -2, 5, 5, -2, 2, TEAM_D);              /* 桶箍 */
    box(-5, -2, 8, 8, -2, 2, METAL_D);
    box(-4, -3, 10, 11, 0, 0, BLACK_);             /* 引信 */
    put(-3, 12, 0, FUSE);
}

static void build_gs_spear(void)
{
    orc_body(0, SKIN_G, SKIN_GD);
    /* 背上的矛筒 */
    box(-3, -3, 7, 13, -2, -1, LEATHER);
    pole(-3, 12, -4, 16, -2, WOOD);
    pole(-3, 12, -3, 17, -1, WOOD);
    /* 手上舉著的長矛，斜向前方 */
    pole(-3, 3, 7, 23, 5, WOOD);
    box(7, 8, 23, 26, 5, 5, METAL);
    put(8, 27, 5, METAL_D);
}

static void build_gs_shaman(void)
{
    /* 薩滿：比較瘦、穿長袍、戴骨頭面具、拿骷髏法杖 */
    box2(-1, 0, 0, 2, 1, 1, LEATHER_D);
    box(-2, 2, 2, 10, -2, 2, TEAM);                /* 長袍 */
    box(-2, 2, 2, 3, -3, 3, TEAM_D);               /* 袍子下擺 */
    box(-1, 2, 10, 13, -2, 2, SKIN_G);             /* 上身 */
    box2(-1, 1, 12, 13, 3, 3, BONE);               /* 骨頭肩飾 */
    box2(0, 0, 6, 12, 3, 3, SKIN_G);               /* 手 */
    box(1, 4, 14, 17, -2, 2, SKIN_G);              /* 頭 */
    box(4, 4, 14, 17, -2, 2, BONE);                /* 骨頭面具 */
    put(4, 16, -1, BLACK_);
    put(4, 16, 1, BLACK_);
    box2(1, 1, 18, 20, 1, 1, BONE);                /* 頭上的骨刺 */
    put(1, 21, 0, BONE);
    /* 法杖：骷髏加發光的綠球 */
    box(2, 2, 0, 20, 4, 4, WOOD);
    box(1, 3, 20, 22, 3, 5, BONE);
    put(3, 21, 3, BLACK_);
    put(3, 21, 5, BLACK_);
    box(2, 2, 23, 24, 4, 4, GLOW_G);
}

/* ---- 網格 ---- */

typedef void (*BuildFn)(void);
static const BuildFn BUILDERS[UNIT_TYPE_COUNT] = {
    [U_GS_WARBOSS] = build_gs_warboss, [U_GS_AXE] = build_gs_axe,     [U_GS_TROLL] = build_gs_troll,
    [U_GS_GOBLIN] = build_gs_goblin,   [U_GS_SPEAR] = build_gs_spear, [U_GS_SHAMAN] = build_gs_shaman,
};

static Model models[UNIT_TYPE_COUNT][NUM_SEATS];
static float heights[UNIT_TYPE_COUNT];
static int loaded[UNIT_TYPE_COUNT];

static int filled(int x, int y, int z)
{
    if (x < 0 || x >= GX || y < 0 || y >= GY || z < 0 || z >= GZ)
        return 0;
    return G[x][y][z] != EMPTY;
}

/* 六個面：法向量、明暗（上面最亮，底面最暗，側面依方向不同） */
static const int FACE_N[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
static const float FACE_SHADE[6] = {0.86f, 0.70f, 1.0f, 0.5f, 0.78f, 0.62f};

static Mesh build_mesh(const Color team[2])
{
    /* 先數有幾個面露在外面 */
    int faces = 0;
    for (int x = 0; x < GX; x++)
        for (int y = 0; y < GY; y++)
            for (int z = 0; z < GZ; z++)
                if (G[x][y][z])
                    for (int f = 0; f < 6; f++)
                        faces += !filled(x + FACE_N[f][0], y + FACE_N[f][1], z + FACE_N[f][2]);
    Mesh m = {0};
    m.vertexCount = faces * 6;
    m.triangleCount = faces * 2;
    m.vertices = MemAlloc((unsigned)m.vertexCount * 3 * sizeof(float));
    m.colors = MemAlloc((unsigned)m.vertexCount * 4);
    int v = 0;
    for (int x = 0; x < GX; x++)
        for (int y = 0; y < GY; y++)
            for (int z = 0; z < GZ; z++) {
                uint8_t c = G[x][y][z];
                if (!c)
                    continue;
                Color base = c == TEAM ? team[0] : c == TEAM_D ? team[1] : PAL[c];
                /* 每一格的顏色有一點點隨機差異，看起來比較有質感 */
                unsigned h = (unsigned)(x * 73856093) ^ (unsigned)(y * 19349663) ^ (unsigned)(z * 83492791);
                float jitter = 0.95f + 0.1f * (float)(h % 100) / 100.0f;
                for (int f = 0; f < 6; f++) {
                    if (filled(x + FACE_N[f][0], y + FACE_N[f][1], z + FACE_N[f][2]))
                        continue;
                    /* 面的四個角：沿法向量那一軸固定，另外兩軸取 0/1 */
                    int ax = f / 2, s = f % 2 == 0 ? 1 : 0;
                    float corner[4][3];
                    static const int UV[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
                    for (int k = 0; k < 4; k++) {
                        float p[3];
                        int a1 = (ax + 1) % 3, a2 = (ax + 2) % 3;
                        p[ax] = (float)s;
                        p[a1] = (float)UV[k][0];
                        p[a2] = (float)UV[k][1];
                        corner[k][0] = (x - CX - 0.5f + p[0]) * VOX;
                        corner[k][1] = (y + p[1]) * VOX;
                        corner[k][2] = (z - CZ - 0.5f + p[2]) * VOX;
                    }
                    /* 兩個三角形；正面朝外（反面的面要反過來排） */
                    static const int TRI_POS[6] = {0, 1, 2, 0, 2, 3};
                    static const int TRI_NEG[6] = {0, 2, 1, 0, 3, 2};
                    const int *tri = s ? TRI_POS : TRI_NEG;
                    float sh = FACE_SHADE[f] * jitter;
                    for (int k = 0; k < 6; k++) {
                        memcpy(&m.vertices[v * 3], corner[tri[k]], sizeof(float) * 3);
                        m.colors[v * 4 + 0] = (unsigned char)fminf(255, base.r * sh);
                        m.colors[v * 4 + 1] = (unsigned char)fminf(255, base.g * sh);
                        m.colors[v * 4 + 2] = (unsigned char)fminf(255, base.b * sh);
                        m.colors[v * 4 + 3] = 255;
                        v++;
                    }
                }
            }
    UploadMesh(&m, false);
    return m;
}

void vox_init(const Color team[NUM_SEATS])
{
    for (int t = 0; t < UNIT_TYPE_COUNT; t++) {
        if (!BUILDERS[t])
            continue;
        memset(G, 0, sizeof(G));
        BUILDERS[t]();
        int top = 0;
        for (int x = 0; x < GX; x++)
            for (int y = 0; y < GY; y++)
                for (int z = 0; z < GZ; z++)
                    if (G[x][y][z] && y + 1 > top)
                        top = y + 1;
        heights[t] = top * VOX;
        for (int seat = 0; seat < NUM_SEATS; seat++) {
            Color tc[2] = {team[seat], ColorBrightness(team[seat], -0.35f)};
            models[t][seat] = LoadModelFromMesh(build_mesh(tc));
        }
        loaded[t] = 1;
    }
}

void vox_close(void)
{
    for (int t = 0; t < UNIT_TYPE_COUNT; t++)
        if (loaded[t])
            for (int seat = 0; seat < NUM_SEATS; seat++)
                UnloadModel(models[t][seat]);
    memset(loaded, 0, sizeof(loaded));
}

int vox_has(UnitType t)
{
    return t >= 0 && t < UNIT_TYPE_COUNT && loaded[t];
}

void vox_draw(UnitType t, int seat, Vector3 base, float yaw, float scale, Color tint)
{
    if (!vox_has(t))
        return;
    DrawModelEx(models[t][seat], base, (Vector3){0, 1, 0}, yaw, (Vector3){scale, scale, scale}, tint);
}

float vox_height(UnitType t)
{
    return vox_has(t) ? heights[t] : 0.9f;
}
