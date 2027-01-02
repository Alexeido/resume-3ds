#include "music.h"
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <tremor/ivorbisfile.h>
#include "games.h"

#define OFF_FILE SD(SS_DIR) "/music.off"
#define SONGS    2
#define BUFS     4
#define FRAMES   4096                  // 128 ms each
#define RATE     32000
#define GAP      (3 * RATE / FRAMES)   // buffers of silence between songs
#define VOLUME   0.45f

static Thread s_thread;
static LightEvent s_event;
static volatile bool s_stop;
static bool s_noDsp;
static s16 *s_pcm;
static float s_gain = 1;          // what it sounds like now
static volatile float s_goal = 1; // and what it is heading for: 0 is paused

static void onFrame(void *arg) { (void)arg; LightEvent_Signal(&s_event); }

static void volume(float v)
{
    float mix[12] = {v, v};
    ndspChnSetMix(0, mix);
}

static bool openSong(OggVorbis_File *o, u32 song)
{
    char path[24];
    snprintf(path, sizeof(path), "romfs:/m/%lu.ogg", song + 1);
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    if (ov_open(f, o, NULL, 0) == 0) return true; // from here on ov_clear closes the file
    fclose(f);
    return false;
}

static void play(void *arg)
{
    (void)arg;
    static ndspWaveBuf buf[BUFS];
    static OggVorbis_File ogg;
    u32 song = (u32)svcGetSystemTick() / 7 % SONGS, gap = 0, failed = 0;
    bool open = false;
    memset(buf, 0, sizeof(buf));
    while (!s_stop) {
        for (int i = 0; i < BUFS && !s_stop; i++) {
            if (buf[i].status != NDSP_WBUF_FREE && buf[i].status != NDSP_WBUF_DONE) continue;
            char *out = (char *)(s_pcm + i * FRAMES * 2);
            const int size = FRAMES * 4;
            int n = 0, part;
            if (gap) gap--;
            else if (!open && failed < SONGS) {
                open = openSong(&ogg, song);
                failed = open ? 0 : failed + 1;
                if (!open) song = (song + 1) % SONGS;
            }
            while (open && !gap && n < size) {
                long got = ov_read(&ogg, out + n, size - n, &part);
                if (got == OV_HOLE) continue;
                if (got <= 0) { ov_clear(&ogg); open = false; song = (song + 1) % SONGS; gap = GAP; break; }
                n += got;
            }
            memset(out + n, 0, size - n);
            DSP_FlushDataCache(out, size);
            memset(&buf[i], 0, sizeof(buf[i]));
            buf[i].data_vaddr = out;
            buf[i].nsamples = FRAMES;
            ndspChnWaveBufAdd(0, &buf[i]);
        }
        LightEvent_WaitTimeout(&s_event, 200 * 1000 * 1000LL);
        // The volume goes up and down here, about every 5 ms, so that nobody has to wait for it.
        float goal = s_goal;
        if (s_gain == goal || s_stop) continue;
        if (!s_gain) ndspChnSetPaused(0, false);
        s_gain += goal > s_gain ? 1 / 30.0f : -1 / 30.0f;
        if (s_gain < 0.01f) s_gain = 0;
        if (s_gain > 0.99f) s_gain = 1;
        volume(VOLUME * s_gain);
        if (!s_gain) ndspChnSetPaused(0, true);
    }
    if (open) ov_clear(&ogg);
}

void musicStart(void)
{
    if (s_thread || !musicOn()) return;
    s_noDsp = R_FAILED(ndspInit());
    if (s_noDsp) return;
    s_pcm = linearAlloc(BUFS * FRAMES * 4);
    if (!s_pcm) { ndspExit(); return; }
    ndspSetOutputMode(NDSP_OUTPUT_STEREO);
    ndspChnReset(0);
    ndspChnSetInterp(0, NDSP_INTERP_LINEAR);
    ndspChnSetRate(0, RATE);
    ndspChnSetFormat(0, NDSP_FORMAT_STEREO_PCM16);
    volume(VOLUME);
    s_gain = s_goal = 1;
    LightEvent_Init(&s_event, RESET_ONESHOT);
    ndspSetCallback(onFrame, NULL);
    s_stop = false;
    s32 prio = 0x30;
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    // Above the rest: it works for a few ms every 128, and a late one can be heard.
    s_thread = threadCreate(play, NULL, 32 * 1024, prio - 1, -2, false);
    if (!s_thread) { ndspExit(); linearFree(s_pcm); s_pcm = NULL; }
}

static void fadeOut(void)
{
    for (int i = 9; i >= 0; i--) { volume(VOLUME * i / 10); svcSleepThread(15 * 1000 * 1000LL); }
}

void musicStop(void)
{
    if (!s_thread) return;
    if (musicOn()) fadeOut();
    s_stop = true;
    LightEvent_Signal(&s_event);
    threadJoin(s_thread, U64_MAX);
    threadFree(s_thread);
    s_thread = NULL;
    ndspSetCallback(NULL, NULL);
    ndspChnWaveBufClear(0);
    ndspExit();
    linearFree(s_pcm);
    s_pcm = NULL;
}

static int s_on = -1; // remembered: the settings ask on every frame, and the SD card is slow
bool musicOn(void) { return s_on >= 0 ? s_on : (s_on = access(OFF_FILE, F_OK) != 0); }
bool musicNoDsp(void) { return s_noDsp; }

bool musicSet(bool on)
{
    if (on == musicOn()) return true;
    if (!(on ? remove(OFF_FILE) == 0 : writeAtomic(OFF_FILE, "1", 1))) return false;
    s_on = on;
    // Paused, not stopped: the song goes on where it was.
    if (!s_thread) { if (on) musicStart(); }
    else s_goal = on;
    return true;
}
