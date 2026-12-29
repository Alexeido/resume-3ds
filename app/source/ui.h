// Dibujo: tarjetas, texto e iconos sobre citro2d.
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

// Mismo orden que UI_ART en el Makefile.
typedef enum { I_DOT, I_CLOUD, I_CHECK, I_WARN, I_UP, I_DOWN, I_STAR, I_CLOCK, I_GEAR, I_SYNC, I_UNDO, I_SERVER,
               I_LINK, I_POWER, I_GAME, I_SPIN, I_BELL, I_CONSOLE, I_PIN, I_CALENDAR, I_QR, I_PEN, I_LOGO, I_COUNT } Icon;

bool uiInit(void);
void uiExit(void);
void uiBegin(void);  // deja lista la pantalla de arriba
void uiBottom(void); // pasa a la de abajo
void uiEnd(void);

void uiRect(float x, float y, float w, float h, u32 color);
void uiRound(float x, float y, float w, float h, float r, u32 color);
void uiIcon(Icon i, float x, float y, float size, u32 color);
void uiLogo(float x, float y); // blanco, a su tamano: 113x22
void uiSpinner(float cx, float cy, float size, u32 color);

// Dibujos de consolas (designs.h). -1: sin dibujo, sale un icono.
void uiConsole(int design, float x, float y, float size);
void uiConsoleBig(int design, float x, float y); // 232x104, cerrada y abierta
int uiDesign(const char *slug);

typedef enum { LEFT, CENTER, RIGHT } Align;
// Una linea; si no cabe en `max` (0: da igual) se corta con puntos suspensivos.
float uiText(float x, float y, float size, u32 color, Align a, float max, const char *s);
// Varias lineas.
void uiWrap(float x, float y, float size, u32 color, float width, const char *s);
