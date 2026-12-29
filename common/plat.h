// Lo que el motor necesita de la plataforma. Hay dos versiones: la de la consola
// (sysmodule/source/plat_3ds.c) y la de los tests (tests/plat_host.c).
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef uintptr_t PlFile;
typedef uint64_t PlSave;
typedef uintptr_t PlDir;

typedef enum {
    PL_OK,
    PL_NOSAVE, // no hay partida (o el juego no esta instalado)
    PL_BUSY,   // el juego esta abierto o abriendose, o ahora no es seguro escribir
    PL_ERR,
} PlStatus;

#define PL_NAME_MAX 262
typedef struct {
    uint16_t name[PL_NAME_MAX]; // UTF-16 terminado en 0
    bool isDir;
    uint32_t size;
} PlDirEnt;

// Con que medidas creo el juego su partida. files = 0: no se sabe.
typedef struct { uint32_t dirs, files; bool dup; } PlFormat;

// ---- SD (rutas ASCII) ----
bool plExists(const char *path);
bool plOpenRead(const char *path, PlFile *f, uint32_t *size);
bool plOpenWrite(const char *path, PlFile *f);                 // crea o vacia
bool plRead(PlFile f, uint32_t off, void *buf, uint32_t len);  // todo o nada
bool plWrite(PlFile f, uint32_t off, const void *buf, uint32_t len);
bool plClose(PlFile f);                                        // false si no se pudo volcar
bool plDelete(const char *path);
bool plRename(const char *from, const char *to);               // sustituye a `to`

// ---- Partida. Mientras esta abierta, el juego no puede arrancar ----
bool plCanWrite(void);                                         // false: ahora mismo no se puede escribir ninguna
// Reserva la partida para una escritura entera (copiar, escribir, comprobar y, si hace
// falta, volver atras) sin que el juego pueda colarse entre medias.
PlStatus plHold(uint64_t tid);
void plRelease(void);
PlStatus plSaveOpen(uint64_t tid, bool write, PlSave *s);  // write: solo con plHold
PlFormat plSaveFormat(PlSave s);
// Crea la partida de un juego que no se ha abierto nunca, vacia; solo con plHold. PL_NOSAVE:
// no se puede, o lo que hay en la SD no es un hueco sin estrenar.
PlStatus plSaveCreate(uint64_t tid, PlFormat f);
bool plSaveUnused(uint64_t tid);
void plSaveClose(PlSave s);                                    // sin commit se descarta
bool plSaveCommit(PlSave s);
bool plSaveDirOpen(PlSave s, const uint16_t *path, PlDir *d);
int plSaveDirNext(PlDir d, PlDirEnt *e);                       // 1 hay, 0 fin, -1 error
void plSaveDirClose(PlDir d);
bool plSaveFileOpen(PlSave s, const uint16_t *path, bool create, uint32_t size, PlFile *f);
bool plSaveMkdir(PlSave s, const uint16_t *path);
bool plSaveRemove(PlSave s, const uint16_t *path, bool isDir); // carpetas: con su contenido
bool plSecureGet(uint64_t tid, bool *has, uint64_t *value);
bool plSecureSet(uint64_t tid, bool has, uint64_t value);

// ---- Resto ----
uint32_t plNow(void);                                          // segundos desde 1970 segun el reloj de la consola, que va en hora local
uint32_t plSaveTime(uint64_t tid);                             // ultima escritura, segundos desde 1970 en hora local; 0: no se sabe
// Cosas que solo puede resolver el usuario: salen como aviso en el menu HOME.
typedef enum { PL_NEWS_CHOOSE, PL_NEWS_OPEN, PL_NEWS_PAIR } PlNewsKind;
void plNews(uint64_t tid, PlNewsKind kind);
void plLight(void);                                            // se ha subido o bajado una partida: luz morada
bool plTitleName(uint64_t tid, char *out, uint32_t cap);       // UTF-8; false si no esta instalado
bool plNetUp(void);                                            // false si no hay conexion
void plNetDown(void);
void plServerAlive(void);                                      // el servidor ha contestado: merece la pena esperarle
uint32_t plAppEpoch(void);                                     // cambia cada vez que se abre una aplicacion
bool plCancelled(void);                                        // hay algo mas urgente, o se acabo el plazo
void plRandom(uint8_t out[32]);                                // impredecible: de aqui salen las claves de TLS
void plLog(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
