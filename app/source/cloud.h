// Lo que la app le pide al servidor, en un hilo aparte para que la pantalla no se pare.
#pragma once
#include <3ds.h>
#include "engine.h"
#include "github.h"

#define HISTORY_MAX 80 // 30 ultimas + 50 fijadas

typedef struct { u32 version, time, size, pinned, saved; char device[24]; int design; } SaveVersion;

typedef enum { JOB_NONE, JOB_PAIR, JOB_TEST, JOB_HISTORY, JOB_RESTORE, JOB_PIN, JOB_OVERVIEW, JOB_ME, JOB_CLOCK, JOB_GHLOGIN /* on: toda la cuenta */, JOB_GHREPOS, JOB_GHJOIN } JobKind;
typedef struct {
    JobKind kind;
    SsConfig cfg;                      // PAIR lo rellena; los demas lo usan
    char addr[96], code[24], name[24]; // PAIR
    u64 tid;
    u32 version, parent, on;           // RESTORE, PIN
    SsResult result;
    int status;                        // HTTP: 200, 404, 409...
    u32 made;                          // RESTORE: version nueva
    char user[24];                     // TEST
    char why[200];                     // si result es de red: explicado para el usuario
    char *library;                     // OVERVIEW: gamesLibrary(); lo libera el hilo
    const char *design;                // ME, junto con name
    GhRepo repo;                       // GHJOIN, junto con name; en cfg entra la de antes y sale la nueva
} Job;

extern SaveVersion g_history[HISTORY_MAX]; // HISTORY y PIN, la mas nueva primero
extern u32 g_historyCount;
void netRelease(void);                 // al salir de la app
extern char g_overview[192 * 1024]; // OVERVIEW: para gamesMerge
extern u32 g_overviewLen;
extern char g_ghCode[16];       // GHLOGIN: lo que hay que escribir en github.com; vacio hasta que llega
#define GH_REPOS 20
extern GhRepo g_ghRepos[GH_REPOS]; // GHLOGIN y GHREPOS
extern u32 g_ghRepoCount;

bool jobStart(const Job *j);    // false si ya hay una en marcha o no hay memoria
bool jobRunning(void);
void jobCancel(void);           // que acabe cuanto antes, con SS_CANCELLED
bool jobFinished(Job *out);     // true una sola vez, al terminar
void jobWait(void);
