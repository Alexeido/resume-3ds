#include "sound.h"
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "games.h"

#define OFF_FILE SD(SS_DIR) "/sounds.off"
#define RATE     32000
#define CHANNELS 6                     // the music has channel 0
#define HEADER   44                    // of the .wav files, always the same: app/art/sounds.py
#define POOL     (700 * 1024)          // for all of them; app/art/sounds.py checks that they fit
#define VOLUME   0.9f

static struct { s16 *pcm; u32 samples; } s_snd[SND_COUNT];
static u8 *s_pool;                     // linearAlloc is not for two threads at once: a single one, from the main one
static size_t s_used;
static ndspWaveBuf s_buf[CHANNELS];
static bool s_ready, s_noDsp;
static volatile bool s_stop;
static Thread s_thread;

static void load(u32 i, const char *name)
{
    char path[32];
    snprintf(path, sizeof(path), "romfs:/s/%s.wav", name);
    FILE *f = fopen(path, "rb");
    if (!f) return;
    fseek(f, 0, SEEK_END);
    long size = ftell(f) - HEADER;
    s16 *pcm = size > 0 && s_used + size <= POOL ? (s16 *)(s_pool + s_used) : NULL;
    if (pcm && fseek(f, HEADER, SEEK_SET) == 0 && fread(pcm, 1, size, f) == (size_t)size) {
        s_used += (size + 31) & ~31;
        DSP_FlushDataCache(pcm, size);
        s_snd[i].samples = size / 4;
        s_snd[i].pcm = pcm; // the last thing: from here on it can be played
    }
    fclose(f);
}

static void loadAll(void *arg) // apart: on a slow SD card it would delay the app
{
    (void)arg;
    static const char *const names[] = {
#define X(id, file) file,
        SOUNDS(X)
#undef X
    };
    for (u32 i = 0; i < SND_COUNT && !s_stop; i++) load(i, names[i]);
}

void soundStart(void)
{
    if (s_ready || !soundOn()) return;
    s_noDsp = R_FAILED(ndspInit()); // it counts its users: the music has its own
    if (s_noDsp) return;
    s_pool = linearAlloc(POOL);
    if (!s_pool) { ndspExit(); return; }
    s_used = 0;
    memset(s_buf, 0, sizeof(s_buf));
    for (int c = 0; c < CHANNELS; c++) {
        float mix[12] = {VOLUME, VOLUME};
        ndspChnReset(1 + c);
        ndspChnSetInterp(1 + c, NDSP_INTERP_LINEAR);
        ndspChnSetRate(1 + c, RATE);
        ndspChnSetFormat(1 + c, NDSP_FORMAT_STEREO_PCM16);
        ndspChnSetMix(1 + c, mix);
    }
    s_ready = true;
    s_stop = false;
    s32 prio = 0x30;
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    s_thread = threadCreate(loadAll, NULL, 16 * 1024, prio + 1, -2, false);
    if (!s_thread) loadAll(NULL);
}

void soundStop(void)
{
    if (!s_ready) return;
    s_ready = false;
    s_stop = true;
    if (s_thread) { threadJoin(s_thread, U64_MAX); threadFree(s_thread); s_thread = NULL; }
    for (int c = 0; c < CHANNELS; c++) ndspChnWaveBufClear(1 + c);
    ndspExit();
    for (u32 i = 0; i < SND_COUNT; i++) s_snd[i].pcm = NULL;
    linearFree(s_pool);
}

void soundPlay(Snd s)
{
    static u32 next, move, tab;
    if (!s_ready || s >= SND_COUNT) return;
    if (s == SND_MOVE1) s += move++ % 4;
    if (s == SND_TAB1) s += tab++ % 2;
    if (!s_snd[s].pcm) return;
    u32 c = next++ % CHANNELS;
    ndspChnWaveBufClear(1 + c);
    memset(&s_buf[c], 0, sizeof(s_buf[c]));
    s_buf[c].data_vaddr = s_snd[s].pcm;
    s_buf[c].nsamples = s_snd[s].samples;
    ndspChnWaveBufAdd(1 + c, &s_buf[c]);
}

static int s_on = -1; // remembered: the settings ask on every frame, and the SD card is slow
bool soundOn(void) { return s_on >= 0 ? s_on : (s_on = access(OFF_FILE, F_OK) != 0); }
bool soundNoDsp(void) { return s_noDsp; }

bool soundSet(bool on)
{
    if (on == soundOn()) return true;
    if (!(on ? remove(OFF_FILE) == 0 : writeAtomic(OFF_FILE, "1", 1))) return false;
    s_on = on;
    if (on) soundStart(); else soundStop();
    return true;
}
