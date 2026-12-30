#include "sfx.h"

#include <math.h>
#include <raylib.h>
#include <stdlib.h>
#include <string.h>

#define RATE 22050

typedef enum { W_SINE, W_SQUARE, W_TRI, W_SAW, W_NOISE } Wav;

/* 一個「聲部」：從 start 秒開始、持續 dur 秒，音高從 f0 滑到 f1，
 * 音量先在 attack 秒內升上去，再依 curve 次方衰減到 0；lp 是雜訊的低通程度（0~1，越大越悶） */
typedef struct {
    Wav wave;
    float f0, f1;
    float start, dur;
    float vol;
    float attack;
    float curve;
    float lp;
} Voice;

static Sound sounds[SFX_COUNT];
static int ready = 0, muted = 0;

static float osc(Wav w, float phase, unsigned *rng, float *lpstate, float lp)
{
    float p = phase - floorf(phase);
    switch (w) {
    case W_SINE: return sinf(2 * PI * p);
    case W_SQUARE: return p < 0.5f ? 0.6f : -0.6f;
    case W_TRI: return 4 * fabsf(p - 0.5f) - 1;
    case W_SAW: return 2 * p - 1;
    case W_NOISE: {
        *rng = *rng * 1103515245u + 12345u;
        float n = ((*rng >> 9) & 0xFFFF) / 32768.0f - 1;
        *lpstate += (n - *lpstate) * (1 - lp);
        return *lpstate * (1 + lp * 2); /* 濾掉高頻後音量會變小，補回來一點 */
    }
    }
    return 0;
}

static Sound synth(const Voice *v, int n)
{
    float total = 0;
    for (int i = 0; i < n; i++)
        if (v[i].start + v[i].dur > total)
            total = v[i].start + v[i].dur;
    int frames = (int)(total * RATE) + 1;
    float *mix = calloc((size_t)frames, sizeof(float));
    unsigned rng = 2463534242u;
    for (int i = 0; i < n; i++) {
        const Voice *s = &v[i];
        int a = (int)(s->start * RATE), len = (int)(s->dur * RATE);
        float phase = 0, lpstate = 0;
        for (int k = 0; k < len && a + k < frames; k++) {
            float t = (float)k / RATE, u = (float)k / len;
            float f = s->f0 + (s->f1 - s->f0) * u;
            phase += f / RATE;
            float env = t < s->attack ? t / s->attack : powf(1 - u, s->curve);
            mix[a + k] += osc(s->wave, phase, &rng, &lpstate, s->lp) * env * s->vol;
        }
    }
    short *pcm = malloc((size_t)frames * sizeof(short));
    for (int k = 0; k < frames; k++) {
        float x = mix[k];
        x = x > 1 ? 1 : x < -1 ? -1 : x;
        pcm[k] = (short)(x * 30000);
    }
    free(mix);
    Wave w = {.frameCount = (unsigned)frames, .sampleRate = RATE, .sampleSize = 16, .channels = 1, .data = pcm};
    Sound snd = LoadSoundFromWave(w);
    UnloadWave(w); /* 會 free(pcm) */
    return snd;
}

#define V(...) ((Voice){__VA_ARGS__})
#define SYNTH(id, ...)                                                                                                 \
    do {                                                                                                               \
        Voice vs_[] = {__VA_ARGS__};                                                                                   \
        sounds[id] = synth(vs_, (int)(sizeof(vs_) / sizeof(vs_[0])));                                                  \
    } while (0)

void sfx_init(void)
{
    InitAudioDevice();
    if (!IsAudioDeviceReady())
        return; /* 沒有音效裝置就安靜地玩 */
    /*                 波形      f0     f1    start  dur   vol   attack curve lp */
    SYNTH(SFX_CLICK, V(W_SQUARE, 1800, 1700, 0, 0.03f, 0.18f, 0.002f, 2, 0));
    SYNTH(SFX_SELECT, V(W_TRI, 660, 990, 0, 0.09f, 0.35f, 0.005f, 1.5f, 0), V(W_SINE, 1320, 1320, 0.07f, 0.1f, 0.25f, 0.005f, 2, 0));
    SYNTH(SFX_STEP, V(W_NOISE, 0, 0, 0, 0.07f, 0.35f, 0.003f, 3, 0.85f), V(W_SINE, 130, 70, 0, 0.08f, 0.4f, 0.003f, 2, 0));
    SYNTH(SFX_DICE, V(W_NOISE, 0, 0, 0.00f, 0.03f, 0.4f, 0.001f, 3, 0.3f), V(W_NOISE, 0, 0, 0.09f, 0.03f, 0.35f, 0.001f, 3, 0.3f),
          V(W_NOISE, 0, 0, 0.16f, 0.025f, 0.3f, 0.001f, 3, 0.3f), V(W_NOISE, 0, 0, 0.27f, 0.03f, 0.35f, 0.001f, 3, 0.3f),
          V(W_NOISE, 0, 0, 0.36f, 0.025f, 0.25f, 0.001f, 3, 0.3f), V(W_NOISE, 0, 0, 0.50f, 0.03f, 0.3f, 0.001f, 3, 0.3f),
          V(W_NOISE, 0, 0, 0.62f, 0.02f, 0.2f, 0.001f, 3, 0.3f));
    SYNTH(SFX_SHOOT, V(W_NOISE, 0, 0, 0, 0.14f, 0.45f, 0.002f, 3, 0.4f), V(W_SQUARE, 900, 180, 0, 0.12f, 0.25f, 0.002f, 2, 0));
    SYNTH(SFX_SWING, V(W_NOISE, 0, 0, 0, 0.2f, 0.5f, 0.09f, 2, 0.75f));
    SYNTH(SFX_HIT, V(W_SINE, 170, 55, 0, 0.2f, 0.9f, 0.002f, 1.5f, 0), V(W_NOISE, 0, 0, 0, 0.06f, 0.5f, 0.001f, 2, 0.5f));
    SYNTH(SFX_MISS, V(W_NOISE, 0, 0, 0, 0.22f, 0.22f, 0.08f, 2, 0.6f), V(W_SINE, 420, 300, 0, 0.18f, 0.15f, 0.01f, 2, 0));
    SYNTH(SFX_DEATH, V(W_SQUARE, 320, 60, 0, 0.55f, 0.3f, 0.005f, 1.2f, 0), V(W_NOISE, 0, 0, 0.05f, 0.3f, 0.25f, 0.01f, 2, 0.8f));
    SYNTH(SFX_HEAL, V(W_SINE, 660, 660, 0, 0.25f, 0.3f, 0.01f, 1.5f, 0), V(W_SINE, 880, 880, 0.08f, 0.25f, 0.3f, 0.01f, 1.5f, 0),
          V(W_SINE, 1320, 1320, 0.16f, 0.35f, 0.3f, 0.01f, 1.5f, 0));
    SYNTH(SFX_BUFF, V(W_TRI, 523, 1046, 0, 0.22f, 0.35f, 0.01f, 1.2f, 0), V(W_SINE, 1568, 1568, 0.12f, 0.2f, 0.25f, 0.005f, 2, 0));
    SYNTH(SFX_SHOUT, V(W_SAW, 110, 85, 0, 0.45f, 0.35f, 0.03f, 1, 0), V(W_SAW, 165, 125, 0, 0.45f, 0.25f, 0.03f, 1, 0),
          V(W_NOISE, 0, 0, 0, 0.35f, 0.2f, 0.03f, 1.5f, 0.7f));
    SYNTH(SFX_BOOM, V(W_NOISE, 0, 0, 0, 0.9f, 0.9f, 0.002f, 2.5f, 0.6f), V(W_SINE, 90, 28, 0, 0.7f, 0.9f, 0.002f, 1.5f, 0));
    SYNTH(SFX_PLAGUE, V(W_NOISE, 0, 0, 0, 0.6f, 0.35f, 0.15f, 1.5f, 0.9f), V(W_TRI, 220, 160, 0, 0.5f, 0.25f, 0.05f, 1.5f, 0),
          V(W_TRI, 233, 170, 0.05f, 0.5f, 0.2f, 0.05f, 1.5f, 0));
    SYNTH(SFX_TURN, V(W_SINE, 880, 880, 0, 0.12f, 0.35f, 0.005f, 1.5f, 0), V(W_SINE, 1175, 1175, 0.1f, 0.2f, 0.35f, 0.005f, 1.5f, 0));
    SYNTH(SFX_TICK, V(W_SQUARE, 1200, 1200, 0, 0.025f, 0.15f, 0.001f, 2, 0));
    SYNTH(SFX_ROUND, V(W_SINE, 523, 523, 0, 0.7f, 0.25f, 0.01f, 1.5f, 0), V(W_SINE, 659, 659, 0.05f, 0.7f, 0.22f, 0.01f, 1.5f, 0),
          V(W_SINE, 784, 784, 0.1f, 0.7f, 0.2f, 0.01f, 1.5f, 0));
    SYNTH(SFX_WIN, V(W_TRI, 523, 523, 0, 0.18f, 0.35f, 0.005f, 1, 0), V(W_TRI, 659, 659, 0.15f, 0.18f, 0.35f, 0.005f, 1, 0),
          V(W_TRI, 784, 784, 0.3f, 0.18f, 0.35f, 0.005f, 1, 0), V(W_TRI, 1046, 1046, 0.45f, 0.6f, 0.4f, 0.005f, 1.5f, 0));
    SYNTH(SFX_LOSE, V(W_TRI, 392, 392, 0, 0.25f, 0.35f, 0.005f, 1, 0), V(W_TRI, 370, 370, 0.22f, 0.25f, 0.35f, 0.005f, 1, 0),
          V(W_TRI, 349, 349, 0.44f, 0.25f, 0.35f, 0.005f, 1, 0), V(W_TRI, 330, 300, 0.66f, 0.7f, 0.4f, 0.005f, 1.5f, 0));
    ready = 1;
}

void sfx_close(void)
{
    if (!ready)
        return;
    for (int i = 0; i < SFX_COUNT; i++)
        UnloadSound(sounds[i]);
    CloseAudioDevice();
    ready = 0;
}

void sfx_play(SfxId id)
{
    if (ready && !muted)
        PlaySound(sounds[id]);
}

#define LATER_MAX 16
static struct {
    SfxId id;
    double at;
    int used;
} later[LATER_MAX];

void sfx_play_later(SfxId id, double delay)
{
    for (int i = 0; i < LATER_MAX; i++)
        if (!later[i].used) {
            later[i].id = id;
            later[i].at = GetTime() + delay;
            later[i].used = 1;
            return;
        }
}

void sfx_update(void)
{
    double now = GetTime();
    for (int i = 0; i < LATER_MAX; i++)
        if (later[i].used && now >= later[i].at) {
            later[i].used = 0;
            sfx_play(later[i].id);
        }
}

void sfx_toggle_mute(void)
{
    muted = !muted;
}

int sfx_muted(void)
{
    return muted;
}
