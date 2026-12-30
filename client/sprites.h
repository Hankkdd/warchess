/* sprites.h — 8 方向的像素圖單位（用 PixelLab 生成，放在 assets/sprites/<名稱>/<方向>.png）
 *
 * 在 3D 棋盤上畫成永遠面向鏡頭的立牌（billboard），依「單位面向」和「鏡頭方向」的夾角，
 * 從 8 個方向裡挑對應的那張。圖裡的洋紅色衣服在載入時換成藍隊或紅隊的顏色。
 * 透明的像素用 shader 丟掉，才不會擋住後面的東西。
 */
#ifndef SPRITES_H
#define SPRITES_H

#include <raylib.h>

#include "game.h"

void sprites_init(const Color team[NUM_SEATS]); /* 要在 InitWindow 之後呼叫；找不到圖的兵種就用別的造型 */
void sprites_close(void);
int sprites_has(UnitType t);
float sprites_height(UnitType t); /* 這個兵種在世界座標裡大約多高（矮人矮一點） */
/* base 是腳底的位置；yaw 是單位面向（度，0 = 面向 +x）；height 是角色在世界座標裡大約多高 */
void sprites_draw(UnitType t, int seat, Camera3D cam, Vector3 base, float yaw, float height, Color tint);

#endif
