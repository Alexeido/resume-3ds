// Lo que comparten la logica (main.c) y el dibujo (screens.c).
#pragma once
#include <3ds.h>
#include "cloud.h"
#include "designs.h"
#include "games.h"
#include "module.h"
#include "scan.h"
#include "tz.h"
#include "ui.h"

// back[] en inputRows y hints[] en screens.c van en este orden.
typedef enum { S_HOME, S_GAME, S_HISTORY, S_SETTINGS, S_NEWS, S_DESIGN, S_CLOCK, S_PICK, S_MERGE, S_SERVER, S_NAME, S_SCAN, S_GHCODE, S_GHREPO } Screen;

typedef enum {
    A_NONE, A_RESET, A_TOGGLE, A_HISTORY, A_CLOUD, A_LOCAL, A_UNDO, A_VERSION, A_OPEN, A_KEEP,
    A_SERVER, A_CONSOLE, A_TEST, A_AUTO, A_MODULE, A_CLOCK, A_CLOCKSW, A_CLOCKNOW, A_CITY,
    A_KEEPSRV, A_GITHUB, A_GHALL, A_GHPICK, A_GHNEW, A_GHGIVE, A_GHAGAIN, A_SCAN, A_TYPE, A_CODE, A_NAMEOK, A_NAMETYPE,
} Action;
typedef enum { SW_NONE, SW_OFF, SW_ON } Switch;
typedef struct { // una fila: lo que se ve y lo que hace
    Action act;
    Icon icon;
    u32 color;
    char title[80], sub[96];
    Switch sw;
    const char *pill;
    int design;        // -2: no lleva consola
    const Title *game; // para dibujar su icono
    u64 tid;
    int value;
    bool star;
} Row;

typedef struct { bool open, yes; char title[64], text[256]; const char *ok; void (*run)(void); } Ask;

#define MAX_ROWS (HISTORY_MAX + 1)
#define ROW_H    39
#define COLS     5
#define GRID_VIS 3
#define NAV_Y    204

typedef struct {
    Screen screen;
    u32 cursor, gridTop;             // juegos
    u32 row, rowTop, rowCount;       // listas
    u32 dcursor, dtop, designCount;  // dibujos de consola
    u8 designs[DESIGN_COUNT];
    bool allDesigns;
    char name[24];                   // de esta consola, mientras se edita
    u8 model;                        // CFGU_GetSystemModel
    int city;
    char status[256];
    u32 statusColor;
    bool syncing, setup, newsSeen;
    u8 offline;      // 1: no se pudo leer la cuenta; 2: ya no deja entrar
    u32 syncSecs;                    // lo que lleva la vuelta en marcha
    const char *busy;                // hay que esperar; el texto
    Ask ask;
} App;
extern App g_app;
extern const Row *g_rowsView;

Title *cur(void);
u32 visibleRows(void);
void say(u32 color, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

// screens.c
int rowsY(void);
void draw(void);
void drawLoading(u32 done, u32 total);
void whenText(u32 localTime, char *out, size_t cap); // "hoy 14:03", "hace 3 dias, 26 dic"
