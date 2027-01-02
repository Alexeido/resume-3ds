// Drawing: cards, text and icons on top of citro2d.
#pragma once
#include <3ds.h>
#include <citro2d.h>

#define RGB(h)     C2D_Color32((h) >> 16 & 0xFF, (h) >> 8 & 0xFF, (h) & 0xFF, 0xFF)
#define COL_BG     RGB(0xE9F0F7)
#define COL_CARD   RGB(0xFFFFFF)
#define COL_LINE   RGB(0xD5E0EB)
#define COL_INK    RGB(0x1F2A3A)
#define COL_DIM    RGB(0x5F6E82)
#define COL_MAIN   RGB(0x0B74C4)
#define COL_SOFT   RGB(0xDCEBF8)
#define COL_OK     RGB(0x248A54)
#define COL_WARN   RGB(0xC46A0A)
#define COL_BAD    RGB(0xC43D2F)
#define COL_WHITE  RGB(0xFFFFFF)
#define COL_SHADE  RGB(0xC3D6E6) // under the cards
// Each part of the app has its own colour (themeOf in screens.c).
#define COL_LEAF   RGB(0x3A8220)
#define COL_SUN    RGB(0xE07C12) // icons only: too light for text
#define COL_RUST   RGB(0xB85A00) // the same one, for text
#define COL_PEACH  RGB(0xFAEDDF)
#define COL_GRAPE  RGB(0x7A5EC6)
#define COL_ROSE   RGB(0xD4527E)

// Same order as UI_ART in the Makefile.
typedef enum { I_DOT, I_CLOUD, I_CHECK, I_WARN, I_UP, I_DOWN, I_STAR, I_CLOCK, I_GEAR, I_SYNC, I_UNDO, I_SERVER,
               I_LINK, I_POWER, I_GAME, I_SPIN, I_BELL, I_CONSOLE, I_PIN, I_CALENDAR, I_QR, I_PEN, I_LOGO,
               I_NOTE, I_PUFF, I_BUDDY, I_BUDDY2, I_BUDDY3, I_GLOBE, I_SOUND, I_LIGHT, I_DONE,
               I_A, I_B, I_X, I_Y, I_L, I_R, I_ZL, I_ZR, I_COUNT } Icon;

bool uiInit(void);
bool uiNew3DS(void);
void uiExit(void);
void uiBegin(void);  // sets up the top screen
void uiBottom(void); // moves on to the bottom one
void uiEnd(void);

void uiRect(float x, float y, float w, float h, u32 color);
void uiRound(float x, float y, float w, float h, float r, u32 color);
void uiGrad(float x, float y, float w, float h, u32 top, u32 bottom);
void uiCard(float x, float y, float w, float h, float r); // white, with a shadow
void uiButton(float x, float y, float w, float h, u32 color, const char *text);
u32 uiMix(u32 a, u32 b, float t);
float uiWave(float seconds); // comes and goes between 0 and 1
bool uiEase(float *v, float to, float speed); // takes `v` closer on each frame, slowing down; true when it arrives
float uiFrame(void);            // how long the last frame took, in seconds
void uiShift(float x, float y); // what is drawn from here on is moved; 0, 0 puts it back
void uiZoom(float cx, float cy, float k); // the same, but bigger or smaller around a point; 1 puts it back
void uiClip(float y, float h);  // bottom screen: nothing is drawn outside these lines; h 0 takes it off
void uiSky(void);            // the background of the top screen
void uiBuddy(float x, float y, bool worried); // the cloud with a face, 72x50
void uiKey(Icon i, float x, float y, u32 color); // I_A to I_ZR, at their own size: 13 high
void uiIcon(Icon i, float x, float y, float size, u32 color);
void uiLogo(float x, float y); // white, at its own size: 113x22
void uiSpinner(float cx, float cy, float size, u32 color);
void uiOutline(float x, float y, float w, float h, float r, float thick, u32 color); // rounded, and empty inside
void uiReveal(Icon i, float x, float y, float part, u32 color); // at its own size, from the left up to `part`
void uiRing(float cx, float cy, float r, float thick, float part, u32 color); // clockwise from the top; part: 0 to 1

// Console pictures (designs.h), or the one of a PC. -1: no picture, an icon is shown.
#define DESIGN_PC 0x10000
static inline bool uiIsPc(int design) { return design >= DESIGN_PC; }
void uiConsole(int design, float x, float y, float size);
void uiConsoleBig(int design, float x, float y); // 232x104, closed and open
int uiDesign(const char *slug);

typedef enum { LEFT, CENTER, RIGHT } Align;
// One line; if it does not fit in `max` (0: no limit) it is cut with an ellipsis.
float uiText(float x, float y, float size, u32 color, Align a, float max, const char *s);
int uiLines(float size, float width, const char *s); // about how many uiWrap will need
// Several lines.
void uiWrap(float x, float y, float size, u32 color, float width, const char *s);
