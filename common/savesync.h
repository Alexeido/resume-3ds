// Cosas compartidas entre la app y el sysmodule.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// 00040130 = sysmodule, 5A5C = nuestro ID, 02 = NATIVE_FIRM
#define SS_MODULE_TID   0x00040130005A5C02ULL
#define SS_MODULE_CXI   "/luma/sysmodules/00040130005A5C02.cxi"
#define SS_CLOCK_TID    0x00040130005A5E02ULL // el reloj, aparte (clock/)
#define SS_CLOCK_CXI    "/luma/sysmodules/00040130005A5E02.cxi"
#define SS_APP_TID      0x00040000005A5D00ULL // nuestra app instalada como .cia
#define SS_PM_CXI       "/luma/sysmodules/pm.cxi"

#define SS_DIR          "/3ds/SaveSync"
#define SS_GAMES_FILE   SS_DIR "/games.txt"    // juegos elegidos, un Title ID por linea
#define SS_LOG_FILE     SS_DIR "/log.txt"
#define SS_LOG_OLD      SS_DIR "/log.old.txt"
#define SS_DISABLE_FILE SS_DIR "/disabled"     // si existe, el sysmodule se cierra solo

#define SS_SYNCED_FILE  SS_DIR "/games.synced" // lista tal y como quedo en el servidor
#define SS_CONFIG_FILE  SS_DIR "/server.txt"   // servidor, puerto e identidad de la consola
#define SS_STATE_DIR    SS_DIR "/state"        // un fichero por juego
#define SS_REQ_DIR      SS_DIR "/req"          // lo que pide el usuario en la app
#define SS_BACKUP_DIR   SS_DIR "/backups"      // copia previa a cada descarga
#define SS_TMP_DIR      SS_DIR "/tmp"
#define SS_JOURNAL_FILE SS_DIR "/restore.txt"  // existe mientras se escribe una partida

#define SS_ICON_DIR     SS_DIR "/icons"        // iconos de juegos que no estan instalados aqui
#define SS_CLOUD_FILE   SS_DIR "/cloud.txt"    // lo ultimo que se vio de la cuenta, para ensenarlo sin red
#define SS_SEEN_FILE    SS_DIR "/seen.txt"     // hasta donde llegan las novedades ya vistas
#define SS_CLOCK_FILE   SS_DIR "/clock.txt"    // ciudad, si el reloj esta activado
#define SS_CLOCK_NOW    SS_DIR "/clock.now"    // la app pide la hora ya
#define SS_CLOCK_LAST   SS_DIR "/clock.last"   // resultado de la ultima vez

#define SS_MAX_GAMES    256
// Lo que contesta FS al abrir una partida que el juego aun no ha creado: no existe, no tiene
// formato, o es solo el hueco reservado al instalar (0xC8A04555, visto en una consola: el
// fichero entero a FF salvo la cabecera). Con <3ds.h>.
#define SS_NO_SAVE(res) (R_SUMMARY(res) == RS_NOTFOUND || R_DESCRIPTION(res) == 340 || R_DESCRIPTION(res) == 341)
#define SS_LINE_LEN     17 // 16 digitos + '\n'
#define SS_GAMES_MAX_BYTES 8192

typedef struct {
    uint32_t count;
    uint64_t ids[SS_MAX_GAMES];
} SsGameList;

// Solo juegos normales: deja fuera camara, ajustes, actualizaciones, DLC y DSiWare.
static inline bool ssIsGameTitle(uint64_t tid) { return (tid >> 32) == 0x00040000u && tid != SS_APP_TID; }

bool ssListContains(const SsGameList *list, uint64_t tid);
bool ssListAdd(SsGameList *list, uint64_t tid);    // false si esta lleno o no es un juego
void ssListRemove(SsGameList *list, uint64_t tid);
// Ignora lineas vacias, comentarios (#) y lineas que no sean un Title ID de juego.
void ssListParse(SsGameList *list, const char *text, size_t len);
// Devuelve los bytes escritos, o 0 si no cabe.
size_t ssListFormat(const SsGameList *list, char *out, size_t cap);
bool ssParseTid(const char *s, size_t len, uint64_t *out); // exactamente 16 digitos hex
void ssFormatTid(uint64_t tid, char out[17]);

// ---- Puerto del sysmodule (IPC) ----
#define SS_PORT "SaveSync"
// 1 Prelaunch: [tid_lo, tid_hi] -> [res, 1 = espera / 0 = adelante]. Lo llama el pm modificado.
// 2 AppSync:   []               -> [res]. Sincronizar ahora; la app deja la sesion abierta.
// 3 Status:    []               -> [res, ocupado, vueltas completadas, ultimo SsResult, hook]
// 4 Reload:    []               -> [res]. La app ha cambiado la lista.
#define SS_CMD_PRELAUNCH 1
#define SS_CMD_APPSYNC   2
#define SS_CMD_STATUS    3
#define SS_CMD_RELOAD    4
#define SS_PM_QUERY      0x5353 // comando extra de pm:dbg: "soy el pm de SaveSync"
