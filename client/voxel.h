/* voxel.h — 單位的體素模型（小方塊公仔）
 *
 * 每個兵種在程式裡用「填方塊」的方式捏出來（見 voxel.c 的 build_*），
 * 啟動時合併成一個網格：只留露在外面的面，每個面依方向烤上明暗，所以不需要光源。
 * 隊伍色（藍／紅）是調色盤裡的特殊顏色，每個兵種為兩隊各建一份網格。
 *
 * 座標：模型原點在腳底中心，+x 是面向的方向，+y 往上。
 */
#ifndef VOXEL_H
#define VOXEL_H

#include <raylib.h>

#include "game.h"

void vox_init(const Color team[NUM_SEATS]); /* 要在 InitWindow 之後呼叫 */
void vox_close(void);
int vox_has(UnitType t); /* 這個兵種有沒有體素模型（還沒做的用舊造型） */
/* yaw：繞 y 軸轉幾度（0 = 面向 +x）；tint 會乘上模型的顏色（已行動的單位用灰色） */
void vox_draw(UnitType t, int seat, Vector3 base, float yaw, float scale, Color tint);
float vox_height(UnitType t); /* 模型高度（世界座標，scale = 1 時），放頭上的標籤用 */

#endif
