// Decide que hacer con cada partida. Portable: se prueba en el PC contra el servidor real.
#pragma once
#include "proto.h"
#include "savesync.h"

typedef enum {
    ST_NONE = '-',
    ST_OK = 'O',        // igual que en la nube
    ST_UPLOAD = 'U',    // falta subir
    ST_DOWNLOAD = 'D',  // hay una mas nueva en la nube; falta bajarla
    ST_CONFLICT = 'C',  // cambiaron las dos: decide el usuario
    ST_FRESH = 'F',     // como C, pero la de aqui la acaba de crear el juego: lo normal es bajar
    ST_NOSAVE = 'N',    // hay partida en la nube, pero aqui el juego no se ha abierto nunca y no se ha podido crear
    ST_ERROR = 'E',
} SsStatus;

typedef struct {
    uint32_t base;      // ultima version del servidor que tuvo esta consola (0: ninguna)
    uint8_t digest[32]; // y su huella
    SsStatus status;
    uint32_t remote;    // ultima version vista en el servidor
    uint32_t backups;   // copias hechas; la ultima es <TID>-<backups>
    char device[24];    // quien subio `remote`
} SsGameState;

static inline bool ssIsConflict(SsStatus s) { return s == ST_CONFLICT || s == ST_FRESH; }

// `acct` NULL: no comprobar de que cuenta es (para la app). false = no hay estado.
bool ssStateParse(SsGameState *g, const char *acct, const char *text, size_t len);
size_t ssStateFormat(const SsGameState *g, const char *acct, char *out, size_t cap);
bool ssWord(const char **p, const char *end, char *out, size_t cap);
bool ssNumber(const char **p, const char *end, uint32_t *v);
bool ssDeviceName(const char **p, const char *end, char out[24]);
void ssGamePath(char *out, size_t cap, const char *dir, uint64_t tid, const char *ext);

// Termina una escritura que se quedo a medias por un apagon. Llamar antes de nada.
SsResult ssRecover(void);
// only = 0: todos los juegos elegidos. *pending: quedo algo por hacer.
SsResult ssSync(uint64_t only, bool *pending);
