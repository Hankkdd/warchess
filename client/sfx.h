/* sfx.h — 簡單的音效：啟動時用程式合成，不需要音檔
 *
 * 每個音效是幾個基本波形（正弦、方波、三角波、雜訊）加上音高滑動和音量包絡疊出來的。
 * 開不了音效裝置（例如沒有音效卡）就全部靜音，不影響遊戲。
 * 網頁版的瀏覽器要等使用者點過畫面才會出聲。
 */
#ifndef SFX_H
#define SFX_H

typedef enum {
    SFX_CLICK = 0, /* 按鈕、選取 */
    SFX_SELECT,    /* 啟動隊員 */
    SFX_STEP,      /* 移動 */
    SFX_DICE,      /* 擲骰 */
    SFX_SHOOT,     /* 射擊出手 */
    SFX_SWING,     /* 近戰出手 */
    SFX_HIT,       /* 命中 */
    SFX_MISS,      /* 沒中 */
    SFX_DEATH,     /* 倒下 */
    SFX_HEAL,      /* 治療 */
    SFX_BUFF,      /* 號令、瞄準、標記這類加成 */
    SFX_SHOUT,     /* 戰嚎、狂熱 */
    SFX_BOOM,      /* 自爆 */
    SFX_PLAGUE,    /* 散播、汲取 */
    SFX_TURN,      /* 輪到你 */
    SFX_TICK,      /* 剩 10 秒內每秒一下 */
    SFX_ROUND,     /* 回合結算 */
    SFX_WIN,
    SFX_LOSE,
    SFX_COUNT
} SfxId;

void sfx_init(void);
void sfx_close(void);
void sfx_play(SfxId id);
/* delay 秒之後再播（例如等擲骰動畫跑完才播命中） */
void sfx_play_later(SfxId id, double delay);
/* 每一幀呼叫一次，播放到時間的延後音效 */
void sfx_update(void);
void sfx_toggle_mute(void);
int sfx_muted(void);

#endif
