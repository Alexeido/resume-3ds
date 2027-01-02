// What the logic (main.c) and the drawing (screens.c) share.
#pragma once
#include <3ds.h>
#include "light.h"
#include "cloud.h"
#include "designs.h"
#include "games.h"
#include "lang.h"
#include "module.h"
#include "scan.h"
#include "tz.h"
#include "ui.h"
#include "update.h"

// back[] in inputRows and hints[] in screens.c follow this order.
typedef enum { S_HOME, S_GAME, S_HISTORY, S_SETTINGS, S_NEWS, S_DESIGN, S_CLOCK, S_PICK, S_MERGE, S_SERVER, S_ALL, S_SCAN, S_GHCODE, S_GHREPO, S_WHO, S_LANG, S_LIGHT, S_DEVICES, S_SCREENS /* how many */ } Screen;

#define PER_SCREEN(list) _Static_assert(sizeof(list) / sizeof(*(list)) == S_SCREENS, "one for each screen")

typedef enum {
    A_NONE, A_RESET, A_TOGGLE, A_HISTORY, A_CLOUD, A_LOCAL, A_UNDO, A_VERSION, A_OPEN, A_KEEP,
    A_SERVER, A_CONSOLE, A_TEST, A_AUTO, A_LIVE, A_MUSIC, A_SOUND, A_MODULE, A_CLOCK, A_CLOCKSW, A_CLOCKNOW, A_CITY,
    A_KEEPSRV, A_GITHUB, A_GHALL, A_GHPICK, A_GHNEW, A_GHGIVE, A_GHAGAIN, A_SCAN, A_TYPE, A_CODE, A_ALLYES, A_ALLNO, A_ALL, A_LANG, A_LANGSET, A_WHO, A_NOTME, A_NEWONE, A_UPDATE, A_LUMA, A_REPORT, A_LIGHT, A_LIGHTMODE, A_LIGHTCOLOR, A_DEVICES, A_DEVICE,
} Action;
typedef enum { SW_NONE, SW_OFF, SW_ON } Switch;
typedef struct { // one row: what is shown and what it does
    Action act;
    Icon icon;
    u32 color;
    char title[128], sub[192];
    Switch sw;
    const char *pill;
    bool todo;         // the pill asks for something
    int design;        // -2: no console on it
    const Title *game; // to draw its icon
    u64 tid;
    int value;
    bool star;
} Row;

typedef struct { bool open, yes; char title[128], text[700]; const char *ok, *no; void (*run)(void); } Ask; // no: NULL is "Cancelar". Without run it only tells something: a single button

#define MAX_ROWS (HISTORY_MAX + 1)
#define ROW_H    39
#define COLS     5
#define GRID_VIS 3
#define NAV_Y    204
#define GAMES_Y  27                  // the grid of games, under its two tabs
#define GAMES_H  59
#define PICS_Y   8                   // and the one of console pictures
#define PICS_H   65

typedef struct {
    Screen screen;
    u32 cursor, gridTop;             // games: index in g_titles, and first row shown of its section
    bool homebrew;                   // which section
    u32 row, rowTop, rowCount;       // lists
    u32 dcursor, dtop, designCount;  // console pictures
    struct { bool on; float top; } pan;   // a list being moved with the finger: the first row shown, which may be halfway
    bool tapped;                          // in this frame something has been touched: the frame goes straight there
    struct { bool on; int x, y; } press;  // what is being touched, which will be chosen on letting go
    u8 designs[DESIGN_COUNT];
    bool allDesigns;
    char name[24];                   // this console's, while editing
    u8 model;                        // CFGU_GetSystemModel
    int city;
    Light light, lightSeen;          // this console's, and the one being shown in its settings
    char status[600];
    u32 statusColor;
    bool syncing, setup, newsSeen;
    bool recovering;                 // setup of a console that was already in the account
    int match;                       // S_WHO: index of the console this one seems to be, -1 if unknown
    u8 offline;      // 1: the account could not be read; 2: it no longer lets us in
    struct {                         // the current pass
        bool known, first, stopping, stuck; // known: the module tells how it goes; first: of all the official ones
        u32 tid, doing, moved, size; // as in SsProgress
        float hold;                  // how long the button to cancel has been held: at 1 it cancels
        u32 speed, done, total;      // bytes per second, 0 if still unknown; games
        bool ended;                  // and it has begun to be drawn
        u64 ending;                  // it went well: since when the bar is being left to fill up
        float shown;                 // games the bar has filled: it follows the real ones without jumping
        u16 order[SS_MAX_GAMES];     // the `total` of them, as positions in g_titles, in the order of the module
    } pass;
    struct {                         // opening the app: everything is read in another thread
        bool on, home;               // home: it will end in the list of games
        volatile float goal;         // how much is done, from 0 to 1
        float shown;                 // and how much the bar shows
    } boot;
    const char *busy;                // must wait; the text
    Ask ask;
} App;
extern App g_app;
extern const Row *g_rowsView;
extern const char *const g_lightColors[LIGHT_COLORS], *const g_lightModes[LIGHT_MODES];
int myDesign(void); // -1 if unknown
u32 lightInk(int color); // how it is drawn on the screen
void lightCell(u32 i, int *x, int *y, int *w, int *h); // where each of its options goes: the modes, and the colours

Title *cur(void);                // NULL if the section is empty
u32 sectionStart(void);
u32 sectionCount(void);
bool onlyOne(void);              // the account has no other console
u32 visibleRows(void);
void say(u32 color, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

// screens.c
int rowsY(void);
void draw(void);
void whenText(u32 localTime, char *out, size_t cap); // "hoy 14:03", "hace 3 dias, 26 dic" (today, 3 days ago)
