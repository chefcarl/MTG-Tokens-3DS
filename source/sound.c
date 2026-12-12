#include "sound.h"

#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHANNELS 8          // sounds can overlap: up to 8 at once

typedef struct {
    s16 *pcm;               // linear memory (the DSP reads it directly)
    u32 frames;
    u32 rate;
    int channels;           // 1 or 2
} Clip;

typedef struct { const char *const *names; int count; Clip *clips; int last; } Group;

static const char *const ADD_FILES[]   = { "card1", "card2", "card3", "card5", "card6", "card7", "card8" };
static const char *const TAP_FILES[]   = { "attack_creature", "attack_directly" };
static const char *const DEATH_FILES[] = { "death" };
static const char *const UP_FILES[]    = { "token_enter", "token_enter_higher" };
static const char *const DOWN_FILES[]  = { "token_exit" };

#define N(a) (int)(sizeof(a) / sizeof((a)[0]))
static Clip addClips[N(ADD_FILES)], tapClips[N(TAP_FILES)], deathClips[1], upClips[N(UP_FILES)], downClips[1];
static Group groups[] = {
    [SFX_ADD]      = { ADD_FILES,   N(ADD_FILES),   addClips,   -1 },
    [SFX_TAP]      = { TAP_FILES,   N(TAP_FILES),   tapClips,   -1 },
    [SFX_DEATH]    = { DEATH_FILES, 1,              deathClips, -1 },
    [SFX_CTR_UP]   = { UP_FILES,    N(UP_FILES),    upClips,    -1 },
    [SFX_CTR_DOWN] = { DOWN_FILES,  1,              downClips,  -1 },
};

static bool ready;
static ndspWaveBuf waveBuf[CHANNELS];
static int nextChannel;

static u32 rd32(const u8 *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((u32)p[3] << 24); }
static u16 rd16(const u8 *p) { return p[0] | (p[1] << 8); }

// Loads a 16-bit PCM WAV (mono or stereo) into linear memory.
static bool load_wav(const char *name, Clip *c)
{
    char path[96];
    snprintf(path, sizeof(path), "romfs:/sfx/%s.wav", name);
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    u8 *file = size > 44 ? malloc(size) : NULL;
    bool ok = file && fread(file, 1, size, f) == (size_t)size;
    fclose(f);
    if (!ok || memcmp(file, "RIFF", 4) || memcmp(file + 8, "WAVE", 4)) { free(file); return false; }

    int fmtCh = 0, bits = 0;
    u32 rate = 0;
    const u8 *data = NULL;
    u32 dataLen = 0;
    for (long pos = 12; pos + 8 <= size; ) {
        u32 len = rd32(file + pos + 4);
        const u8 *body = file + pos + 8;
        if (!memcmp(file + pos, "fmt ", 4) && len >= 16) {
            if (rd16(body) != 1) break;           // PCM only
            fmtCh = rd16(body + 2);
            rate = rd32(body + 4);
            bits = rd16(body + 14);
        } else if (!memcmp(file + pos, "data", 4)) {
            data = body;
            dataLen = len;
            if ((long)(pos + 8 + dataLen) > size) dataLen = size - pos - 8;
        }
        pos += 8 + len + (len & 1);
    }
    ok = data && bits == 16 && (fmtCh == 1 || fmtCh == 2) && rate > 0;
    if (ok) {
        c->pcm = linearAlloc(dataLen);
        ok = c->pcm != NULL;
        if (ok) {
            memcpy(c->pcm, data, dataLen);
            DSP_FlushDataCache(c->pcm, dataLen);
            c->channels = fmtCh;
            c->rate = rate;
            c->frames = dataLen / (2 * fmtCh);
        }
    }
    free(file);
    return ok;
}

bool sound_init(void)
{
    if (R_FAILED(ndspInit())) return false;   // no dspfirm.cdc: stay silent
    ndspSetOutputMode(NDSP_OUTPUT_STEREO);
    int loaded = 0;
    for (int g = 0; g < N(groups); g++)
        for (int i = 0; i < groups[g].count; i++)
            if (load_wav(groups[g].names[i], &groups[g].clips[i])) loaded++;
    for (int ch = 0; ch < CHANNELS; ch++) {
        ndspChnReset(ch);
        ndspChnSetInterp(ch, NDSP_INTERP_LINEAR);
        float mix[12] = { 0.9f, 0.9f };          // front left / right
        ndspChnSetMix(ch, mix);
    }
    srand((unsigned)osGetTime());
    ready = loaded > 0;
    return ready;
}

void sound_exit(void)
{
    if (!ready) return;
    for (int ch = 0; ch < CHANNELS; ch++) ndspChnWaveBufClear(ch);
    for (int g = 0; g < N(groups); g++)
        for (int i = 0; i < groups[g].count; i++)
            if (groups[g].clips[i].pcm) linearFree(groups[g].clips[i].pcm);
    ndspExit();
    ready = false;
}

void sound_play(SfxKind kind)
{
    if (!ready || kind < 0 || kind >= N(groups)) return;
    Group *g = &groups[kind];
    int i = rand() % g->count;
    // the numbered card sounds never repeat twice in a row
    if (g->count > 1 && i == g->last) i = (i + 1 + rand() % (g->count - 1)) % g->count;
    g->last = i;
    Clip *c = &g->clips[i];
    if (!c->pcm) return;

    // use the next channel that isn't busy (or the oldest one)
    int ch = nextChannel;
    for (int k = 0; k < CHANNELS; k++) {
        int t = (nextChannel + k) % CHANNELS;
        if (!ndspChnIsPlaying(t)) { ch = t; break; }
    }
    nextChannel = (ch + 1) % CHANNELS;

    ndspChnWaveBufClear(ch);
    ndspChnSetFormat(ch, c->channels == 2 ? NDSP_FORMAT_STEREO_PCM16 : NDSP_FORMAT_MONO_PCM16);
    ndspChnSetRate(ch, (float)c->rate);
    memset(&waveBuf[ch], 0, sizeof(waveBuf[ch]));
    waveBuf[ch].data_vaddr = c->pcm;
    waveBuf[ch].nsamples = c->frames;
    ndspChnWaveBufAdd(ch, &waveBuf[ch]);
}
