// Los juegos (instalados aqui o solo en otras consolas), las consolas de la cuenta y las novedades.
#pragma once
#include <3ds.h>
#include <citro2d.h>
#include "engine.h"

#define SD(path) "sdmc:" path
#define ICON_BYTES (48 * 48 * 2)
#define MAX_DEVICES 32

typedef enum { SAVE_NO, SAVE_YES, SAVE_UNKNOWN } SaveState;
typedef struct {
    bool known, selected;             // esta en la cuenta; marcado en ella
    u32 version, created, saved;      // ultima partida; fechas en hora local, 0 = no se sabe
    char dev[17], device[24];         // que consola la subio
    int design;
    u32 where;                        // que consolas lo tienen instalado: un bit por indice de g_devices
} Cloud;
typedef struct {
    u64 id;
    char name[160];
    bool installed;
    SaveState save;
    u32 saved;                        // fecha de la partida de aqui; 0 = no se sabe
    SsGameState st;
    Cloud cloud;
    C3D_Tex tex;
    bool icon;
    bool pick;                        // primera configuracion: marcado
    u8 keep;                          // y que partida se queda: KEEP_*
} Title;
enum { KEEP_NONE, KEEP_LOCAL, KEEP_CLOUD };

typedef struct { char id[17], name[24]; int design; u32 seen; } Device;
typedef struct { u64 tid; int device; } News; // tid 0: consola nueva

extern Title *g_titles;
extern u32 g_count;
extern SsGameList g_sel;
extern SsConfig g_cfg;
extern bool g_paired;
extern Device g_devices[MAX_DEVICES];
extern u32 g_deviceCount;
extern int g_me;                      // indice de esta consola, -1 si no se sabe
extern News g_news[40];
extern u32 g_newsCount, g_newsSince;  // since 0: es la primera vez

void gamesLoad(void (*progress)(u32 done, u32 total));
void gamesFree(void);
void gamesSort(void);
Title *gamesFind(u64 tid);
void gamesDrawIcon(const Title *t, float x, float y, float size, bool faded);
bool gamesLoadSelection(void);
bool gamesSaveSelection(void);
bool gamesToggle(Title *t, const char **error);
void gamesLoadStates(void);
char *gamesLibrary(void);             // lo instalado, para el servidor. Hay que liberarlo
bool gamesMerge(const char *text, size_t len); // respuesta de /v1/overview
void gamesLoadCloudFile(void);
void newsUpdate(void);                // compara con lo visto la ultima vez y lo apunta
u8 gamesNewest(const Title *t);       // KEEP_NONE si no se puede saber
void configLoad(void);
bool configSave(const SsConfig *c);
u32 localNow(void);
bool writeAtomic(const char *path, const void *data, size_t len); // temporal y renombrar
bool readIcon(u64 tid, u16 out[48 * 48]); // del juego instalado; se puede llamar desde otro hilo
static inline bool gamesChosen(const Title *t) { return ssListContains(&g_sel, t->id); }
