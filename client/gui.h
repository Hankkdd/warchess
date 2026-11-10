#ifndef GUI_H
#define GUI_H

#include "app.h"

/* raylib 主迴圈；shot_path 不是 NULL 時，開戰一段時間後（或對局結束時）截圖存檔並結束。
 * font_path 是含中文的 .ttf；NULL 就自動找。回傳程式結束碼。 */
int gui_run(App *a, const char *shot_path, const char *font_path);

/* 拆開的版本（網頁版用）：初始化失敗回傳 -1；gui_frame 回傳 0 表示該結束了 */
int gui_init(const char *shot_path, const char *font_path);
int gui_frame(App *a);
void gui_close(void);
/* 模型展示模式：不顯示遊戲，把所有體素模型放大轉著看（網頁版 ?gallery=1） */
void gui_set_gallery(int on);

#endif
