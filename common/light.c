#include "light.h"
#include "engine.h"
#include <stdio.h>
#include <string.h>

// NEVER send computed data, or data read from a file: the chip behind this light also handles turning the console on, so
// it only gets these tables, which are made when building. The first four values: how long the 32 steps last, in 1/16 s
// (never 0); how smooth they are; the pause before starting again, 0xFF to play it only once; and padding. Then the 32
// steps of red, of green and of blue.
#define BREATH 0x40, 0x40
#define BLINK  0x30, 0x10
#define PULSE  0x50, 0x50
#define AGAIN  0x00
#define ONCE   0xFF

#define V(step, color) (((step) * (color) + 127) / 255)
#define REST8 0, 0, 0, 0, 0, 0, 0, 0
#define UP(c)   V(0, c), V(1, c), V(2, c), V(4, c), V(6, c), V(8, c), V(11, c), V(14, c), V(18, c), V(21, c), V(24, c), V(26, c), V(28, c), V(30, c), V(31, c), V(32, c)
#define DOWN(c) V(32, c), V(31, c), V(30, c), V(28, c), V(26, c), V(24, c), V(21, c), V(18, c), V(14, c), V(11, c), V(8, c), V(6, c), V(4, c), V(2, c), V(1, c), V(0, c)
#define TWO(c)  V(32, c), V(32, c), 0, 0, 0, V(32, c), V(32, c), 0, REST8, REST8, REST8
#define ONE(c)  V(1, c), V(11, c), V(27, c), V(45, c), V(61, c), V(71, c), V(71, c), V(61, c), V(45, c), V(27, c), V(11, c), V(1, c), 0, 0, 0, 0, REST8, REST8
#define BREATHING(loop, r, g, b) {BREATH, loop, 0, UP(r), DOWN(r), UP(g), DOWN(g), UP(b), DOWN(b)}
#define BLINKING(loop, r, g, b)  {BLINK, loop, 0, TWO(r), TWO(g), TWO(b)}
#define PULSING(r, g, b)         {PULSE, ONCE, 0, ONE(r), ONE(g), ONE(b)}

// As this light shows them, not a screen: its red and its green are much stronger than its blue. None of them is the
// green of StreetPass or the blue of SpotPass.
#define COLORS(X) \
    X(0, 170, 140)   /* turquoise */ \
    X(76, 0, 255)    /* purple */ \
    X(255, 0, 90)    /* pink */ \
    X(255, 0, 0)     /* red */ \
    X(255, 50, 0)    /* orange */ \
    X(255, 130, 0)   /* yellow */ \
    X(60, 170, 200)  /* sky */ \
    X(200, 140, 130) /* white */
static const char *const s_colors[LIGHT_COLORS] = {"turquoise", "purple", "pink", "red", "orange", "yellow", "sky", "white"};
static const char *const s_modes[LIGHT_MODES] = {"breath", "blink", "none"};

#define LOOP(r, g, b) {BREATHING(AGAIN, r, g, b), BLINKING(AGAIN, r, g, b)},
#define TURN(r, g, b) {BREATHING(ONCE, r, g, b), BLINKING(ONCE, r, g, b)},
#define DONE(r, g, b) PULSING(r, g, b),
static const uint8_t s_loop[LIGHT_COLORS][2][100] = {COLORS(LOOP)};
static const uint8_t s_turn[LIGHT_COLORS][2][100] = {COLORS(TURN)};
static const uint8_t s_done[LIGHT_COLORS][100] = {COLORS(DONE)};
static const uint8_t s_off[100] = {PULSE, ONCE, 0};

static bool dark(Light l) { return l.color >= LIGHT_COLORS || l.mode >= LIGHT_NONE; }
const uint8_t *lightOn(Light l) { return dark(l) ? NULL : s_loop[l.color][l.mode]; }
const uint8_t *lightRound(Light l) { return dark(l) ? NULL : s_turn[l.color][l.mode]; }
const uint8_t *lightDone(Light l) { return dark(l) ? NULL : s_done[l.color]; }
const uint8_t *lightOff(void) { return s_off; }

Light lightParse(const char *text, size_t len)
{
    char color[12], mode[12];
    const char *p = text, *end = text + len;
    Light l = {0}, usual = {0};
    if (!ssWord(&p, end, color, sizeof(color)) || !ssWord(&p, end, mode, sizeof(mode))) return usual;
    while (l.color < LIGHT_COLORS && strcmp(color, s_colors[l.color]) != 0) l.color++;
    while (l.mode < LIGHT_MODES && strcmp(mode, s_modes[l.mode]) != 0) l.mode++;
    return l.color < LIGHT_COLORS && l.mode < LIGHT_MODES ? l : usual;
}

size_t lightFormat(Light l, char *out, size_t cap)
{
    return (size_t)snprintf(out, cap, "%s %s\n", s_colors[l.color % LIGHT_COLORS], s_modes[l.mode % LIGHT_MODES]);
}

#ifdef __3DS__
#include <3ds.h>
void lightSend(const uint8_t *table)
{
    Handle ptm;
    if (!table || R_FAILED(srvGetServiceHandle(&ptm, "ptm:sysm"))) return;
    u32 *cmd = getThreadCommandBuffer();
    cmd[0] = IPC_MakeHeader(0x801, 25, 0);
    memcpy(cmd + 1, table, 100);
    svcSendSyncRequest(ptm);
    svcCloseHandle(ptm);
}
#endif
