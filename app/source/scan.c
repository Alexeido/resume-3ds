#include "scan.h"
#include <citro2d.h>
#include <quirc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define W 400
#define H 240
#define BYTES (W * H * 2)

static Thread s_thread;
static Handle s_stop;
static LightLock s_lock;                  // s_frame, s_fresh, s_text, s_got
static u16 *s_frame;                      // the last whole frame
static bool s_fresh, s_got;
static char s_text[200];
static volatile Result s_error;
static C3D_Tex s_tex;

static void look(struct quirc *q, const u16 *px)
{
    static struct quirc_code code;        // about 13 KB between both: keep them off the stack
    static struct quirc_data data;
    u8 *gray = quirc_begin(q, NULL, NULL);
    for (u32 i = 0; i < W * H; i++) gray[i] = (u8)(((px[i] >> 11) * 2 + (px[i] >> 5 & 63) * 2 + (px[i] & 31) * 2) * 255 / 250);
    quirc_end(q);
    for (int i = 0; i < quirc_count(q); i++) {
        quirc_extract(q, i, &code);
        if (quirc_decode(&code, &data) != QUIRC_SUCCESS || data.payload_len <= 0 || data.payload_len >= (int)sizeof(s_text)) continue;
        LightLock_Lock(&s_lock);
        memcpy(s_text, data.payload, data.payload_len);
        s_text[data.payload_len] = '\0';
        s_got = true;
        LightLock_Unlock(&s_lock);
        return;
    }
}

static Result cameraOn(Handle *broken, u32 *unit)
{
    Result r = camInit();
    if (R_FAILED(r)) return r;
    CAMU_SetSize(SELECT_OUT1, SIZE_CTR_TOP_LCD, CONTEXT_A);
    CAMU_SetOutputFormat(SELECT_OUT1, OUTPUT_RGB_565, CONTEXT_A);
    CAMU_SetFrameRate(SELECT_OUT1, FRAME_RATE_30);
    CAMU_SetNoiseFilter(SELECT_OUT1, true);
    CAMU_SetAutoExposure(SELECT_OUT1, true);
    CAMU_SetAutoWhiteBalance(SELECT_OUT1, true);
    r = CAMU_Activate(SELECT_OUT1);
    if (R_SUCCEEDED(r)) r = CAMU_GetBufferErrorInterruptEvent(broken, PORT_CAM1);
    CAMU_SetTrimming(PORT_CAM1, false);
    if (R_SUCCEEDED(r)) r = CAMU_GetMaxBytes(unit, W, H);
    if (R_SUCCEEDED(r)) r = CAMU_SetTransferBytes(PORT_CAM1, *unit, W, H);
    if (R_SUCCEEDED(r)) r = CAMU_ClearBuffer(PORT_CAM1);
    return r;
}

static void run(void *arg)
{
    (void)arg;
    srvSetBlockingPolicy(true);           // if something else has the camera, fail instead of waiting
    u16 *raw = linearAlloc(BYTES);
    struct quirc *q = quirc_new();
    Handle ev[3] = {s_stop, 0, 0};        // stop, frame, error
    u32 unit = 0;
    Result r = raw && q && quirc_resize(q, W, H) == 0 ? cameraOn(&ev[2], &unit) : MAKERESULT(RL_FATAL, RS_OUTOFRESOURCE, RM_APPLICATION, RD_OUT_OF_MEMORY);
    if (R_SUCCEEDED(r)) r = CAMU_SetReceiving(&ev[1], raw, PORT_CAM1, BYTES, (s16)unit);
    if (R_SUCCEEDED(r)) r = CAMU_StartCapture(PORT_CAM1);
    u32 silent = 0;
    while (R_SUCCEEDED(r)) {
        s32 i = -1;
        Result w = svcWaitSynchronizationN(&i, ev, 3, false, 1000 * 1000 * 1000LL);
        if (R_FAILED(w) || R_DESCRIPTION(w) == RD_TIMEOUT) { // one second without an image
            if (++silent < 5) continue;
            r = MAKERESULT(RL_PERMANENT, RS_INVALIDSTATE, RM_CAM, RD_TIMEOUT);
            break;
        }
        if (i == 0) break;
        silent = 0;
        svcCloseHandle(ev[1]);
        ev[1] = 0;
        if (i == 2) CAMU_ClearBuffer(PORT_CAM1);
        else {
#ifdef SS_EMU // the emulator has nothing to look at: the image comes from a file
            FILE *f = fopen("sdmc:/camara.bin", "rb");
            if (f) { fread(raw, 1, BYTES, f); fclose(f); }
#endif
            LightLock_Lock(&s_lock);
            memcpy(s_frame, raw, BYTES);
            s_fresh = true;
            LightLock_Unlock(&s_lock);
            look(q, s_frame);             // only this thread writes s_frame
        }
        r = CAMU_SetReceiving(&ev[1], raw, PORT_CAM1, BYTES, (s16)unit);
        if (i == 2 && R_SUCCEEDED(r)) r = CAMU_StartCapture(PORT_CAM1);
    }
    bool busy = false;
    CAMU_StopCapture(PORT_CAM1);
    for (int i = 0; i < 500 && R_SUCCEEDED(CAMU_IsBusy(&busy, PORT_CAM1)) && busy; i++) svcSleepThread(1000 * 1000);
    CAMU_ClearBuffer(PORT_CAM1);
    CAMU_Activate(SELECT_NONE);
    camExit();
    if (ev[1]) svcCloseHandle(ev[1]);
    if (ev[2]) svcCloseHandle(ev[2]);
    if (q) quirc_destroy(q);
    if (raw) linearFree(raw);
    s_error = r;
}

bool scanStart(void)
{
    s32 prio = 0x30;
    if (s_thread) return true;
    LightLock_Init(&s_lock);
    s_fresh = s_got = false;
    s_error = 0;
    s_frame = calloc(1, BYTES);
    bool tex = s_frame && C3D_TexInit(&s_tex, 512, 256, GPU_RGB565);
    if (!tex || R_FAILED(svcCreateEvent(&s_stop, RESET_STICKY))) goto fail;
    memset(s_tex.data, 0, s_tex.size);
    C3D_TexFlush(&s_tex);
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    s_thread = threadCreate(run, NULL, 0x10000, prio + 1, -2, false);
    if (s_thread) return true;
    svcCloseHandle(s_stop);
fail:
    if (tex) C3D_TexDelete(&s_tex);
    free(s_frame);
    s_frame = NULL;
    return false;
}

void scanStop(void)
{
    if (!s_thread) return;
    svcSignalEvent(s_stop);
    threadJoin(s_thread, U64_MAX);
    threadFree(s_thread);
    s_thread = NULL;
    svcCloseHandle(s_stop);
    C3D_TexDelete(&s_tex);
    free(s_frame);
    s_frame = NULL;
}

void scanDraw(void)
{
    static const Tex3DS_SubTexture sub = {W, H, 0.0f, 1.0f, W / 512.0f, 1.0f - H / 256.0f};
    if (!s_thread) return;
    LightLock_Lock(&s_lock);
    if (s_fresh) { // the GPU wants the image in 8x8 blocks
        u16 *out = s_tex.data;
        for (u32 y = 0; y < H; y++) {
            u32 my = (y & 1) << 1 | (y & 2) << 2 | (y & 4) << 3;
            for (u32 x = 0; x < W; x++)
                out[((y >> 3) * 64 + (x >> 3)) * 64 + (my | (x & 1) | (x & 2) << 1 | (x & 4) << 2)] = s_frame[y * W + x];
        }
        C3D_TexFlush(&s_tex);
        s_fresh = false;
    }
    LightLock_Unlock(&s_lock);
    C2D_DrawImageAt((C2D_Image){&s_tex, &sub}, 0, 0, 0.5f, NULL, 1, 1);
}

bool scanGot(char *out, size_t cap)
{
    LightLock_Lock(&s_lock);
    bool got = s_got;
    if (got) strlcpy(out, s_text, cap);
    s_got = false;
    LightLock_Unlock(&s_lock);
    return got;
}

Result scanError(void) { return s_error; }
