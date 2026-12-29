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

// Same order as UI_ART in the Makefile.
typedef enum { I_DOT, I_CLOUD, I_CHECK, I_WARN, I_UP, I_DOWN, I_STAR, I_CLOCK, I_GEAR, I_SYNC, I_UNDO, I_SERVER,
               I_LINK, I_POWER, I_GAME, I_SPIN, I_BELL, I_CONSOLE, I_PIN, I_CALENDAR, I_QR, I_PEN, I_LOGO, I_COUNT } Icon;

bool uiInit(void);
void uiExit(void);
void uiBegin(void);  // sets up the top screen
void uiBottom(void); // moves on to the bottom one
void uiEnd(void);

void uiRect(float x, float y, float w, float h, u32 color);
void uiRound(float x, float y, float w, float h, float r, u32 color);
void uiIcon(Icon i, float x, float y, float size, u32 color);
void uiLogo(float x, float y); // white, at its own size: 113x22
void uiSpinner(float cx, float cy, float size, u32 color);

// Console pictures (designs.h). -1: no picture, an icon is shown.
void uiConsole(int design, float x, float y, float size);
void uiConsoleBig(int design, float x, float y); // 232x104, closed and open
int uiDesign(const char *slug);

typedef enum { LEFT, CENTER, RIGHT } Align;
// One line; if it does not fit in `max` (0: no limit) it is cut with an ellipsis.
float uiText(float x, float y, float size, u32 color, Align a, float max, const char *s);
// Several lines.
void uiWrap(float x, float y, float size, u32 color, float width, const char *s);
