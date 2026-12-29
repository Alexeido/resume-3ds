// Un repositorio de GitHub en lugar de un servidor. Contesta a las mismas peticiones que
// server/savesync_server.py (/v1/sync, /v1/save...), asi que el motor y la app no notan la
// diferencia. En el repositorio:
//   index.txt             lo ultimo de cada juego, y las consolas. Se lee en cada vuelta
//   history/<TID>.txt     versiones de un juego, la mas nueva primero
//   saves/<TID>/<n>.sspk  las partidas (ver pack.h)
//   library.txt, icons/   que juegos tiene instalados cada consola, y sus iconos
// Todo cambio es un solo commit que GitHub solo acepta si nadie ha hecho otro desde que se
// leyo el indice: dos consolas no pueden pisarse, ni quedar una partida sin su historial.
#pragma once
#include "net.h"
#include "plat.h"
#include "proto.h"

#define GH_TOKEN_FILE "/3ds/SaveSync/github.txt" // "aplicacion permiso renovacion|-"

SsResult ghHello(const SsConfig *cfg);
SsResult ghRequest(SsSession *s, const SsReq *q, int *status);

// ---- Entrar y elegir repositorio (common/github_app.c; solo la app) ----

typedef struct { char user[16], device[64]; uint32_t interval, expires; } GhLogin;
typedef enum { GH_WAIT, GH_YES, GH_EXPIRED, GH_DENIED } GhAnswer;
typedef struct { char name[141], branch[64]; bool closed; } GhRepo; // closed: privado
#define GH_REPO_NAME "partidas-3ds" // el que crea la app
SsResult ghLoginStart(const char *client, const char *scope, GhLogin *l); // scope: NULL si es una GitHub App; // `user` es lo que se escribe en github.com/login/device
SsResult ghLoginPoll(GhLogin *l, GhAnswer *a);         // no llamar mas a menudo que l->interval
SsResult ghRepos(GhRepo *out, uint32_t cap, uint32_t *count); // a los que se le ha dado permiso
// Con permiso para toda la cuenta: el repositorio `prefer` si se puede, o el GH_REPO_NAME del
// usuario, que se crea privado si no existe. status 200; o 301 si le han cambiado el nombre.
SsResult ghAuto(const char *prefer, GhRepo *out, int *status);
// Prepara el repositorio si es nuevo y apunta esta consola. `old`: la que ya era, si es el mismo.
SsResult ghJoin(const GhRepo *repo, const char *name, const SsConfig *old, SsConfig *out);

// ---- Interno: entre github.c y github_app.c ----

extern const char *g_ghApi, *g_ghWeb; // las pruebas los cambian
extern uint16_t g_ghPort;
extern NetKind g_ghKind;

typedef struct { char *text; uint32_t len, cap; } GhText;
extern GhText g_ghIndex, g_ghHist;
extern char g_ghAccess[720], g_ghRefresh[720], g_ghClient[64];
extern uint32_t g_ghDate; // hora UTC de la ultima respuesta

typedef struct {
    const char *method, *path, *accept, *body;
    bool web; // github.com en vez de api.github.com, y sin permiso
    bool once; // solo se puede preguntar una vez: ya conectados, no se corta ni se repite
    uint32_t len, maxReply;
    SsResult (*send)(void *ctx); // en lugar de `body`: manda `len` bytes con netSend
    void *sendCtx;
    SsSink sink; // solo con 200 o 201
    void *ctx;
} GhCall;
SsResult ghCall(const GhCall *c, int *status);
SsResult ghFailed(int status); // que significa un codigo que no es 200
bool ghSaveTokens(void);

// Escaner de JSON: avisa de cada valor suelto, con su clave y su profundidad.
typedef struct GhJson {
    void (*on)(struct GhJson *j, const char *key, const char *value);
    void *ctx;
    int depth;
    bool inString, have;
    uint8_t esc;
    uint32_t len, uni;
    char key[32], str[720];
} GhJson;
bool ghJson(void *json, const void *data, uint32_t len); // es un SsSink
bool ghCollect(void *text, const void *data, uint32_t len); // otro: a un GhText

// Una palabra sin espacios: nombres legibles en el fichero, "The+Legend+of+Zelda".
void ghWord(const char *utf8, char *out, size_t cap);
bool ghFromHex(const char *hex, char *word, size_t cap);
void ghToHex(const char *word, char *hex, size_t cap); // "-" si no hay nada
void ghPlain(const char *word, char *utf8, size_t cap);

typedef struct {
    uint64_t tid;
    uint32_t selected, version, file, size, created, saved; // file: el paquete que usa esa version
    char digest[65], dev[17], devName[80], design[32], name[250];
} GhGame;
typedef struct { uint32_t slot, seen; char id[17], name[80], design[32]; } GhDevice;
typedef struct { uint32_t version, file, size, created, saved, pinned; char dev[17], devName[80], design[32], digest[65]; } GhVersion;
const char *ghNext(const GhText *t, const char *line); // siguiente linea; NULL para empezar y al acabar
bool ghGameParse(const char *line, GhGame *g);
bool ghDeviceParse(const char *line, GhDevice *d);
bool ghVersionParse(const char *line, GhVersion *v);
bool ghFind(uint64_t tid, GhGame *g); // false: no esta; queda vacio con su tid
bool ghPut(const GhGame *g);
bool ghDevice(const char *id, GhDevice *d);
bool ghPutDevice(const GhDevice *d);
bool ghPutVersion(const GhVersion *v); // nueva, delante; o cambia la que ya hay

typedef struct { char path[48]; const void *data; uint32_t len; PlFile file; bool del; } GhChange;
#define GH_CHANGES 24
typedef struct {
    GhChange change[GH_CHANGES];
    uint32_t count;     // 0: no hay nada que cambiar
    int status, tries;  // status: lo que se contesta; si no es 200 no se guarda nada
    SsResult result;
    char message[200];
} GhPlan;
GhChange *ghChange(GhPlan *p, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
bool ghChangeIndex(GhPlan *p); // el indice tal como esta en memoria; una vez, y lo ultimo
// Prepara los cambios sobre el indice en memoria y los guarda; si otra consola se adelanta,
// vuelve a leer y a preparar.
SsResult ghEdit(void (*plan)(void *ctx, GhPlan *p), void *ctx, int *status);
SsResult ghLoad(bool fresh);                                  // el indice
SsResult ghGet(const char *path, SsSink sink, void *ctx, uint32_t max, int *status);
SsResult ghLoadHistory(uint64_t tid, uint32_t version);       // version 0: no hay
// Apunta la version nueva `v` en el historial y en el indice, y quita las que sobran.
bool ghAddVersion(GhPlan *p, GhGame *g, const GhVersion *v);
void ghForget(void);                                          // el indice en memoria ya no vale
void ghUse(const SsConfig *cfg);
// Lo que solo pide la app. El modulo no lo lleva: contesta 404.
SsResult ghAppRequest(const SsConfig *cfg, const SsReq *q, int *status);
