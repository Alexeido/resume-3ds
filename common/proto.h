// Cliente del servidor: HTTP con peticiones y respuestas firmadas (ver server/).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    SS_OK,
    SS_NOT_PAIRED,
    SS_OFFLINE,
    SS_ERR_NET,       // el servidor no responde
    SS_ERR_AUTH,      // el servidor no reconoce esta consola
    SS_ERR_PROTO,     // respuesta con firma mala o sin sentido
    SS_ERR_IO,        // SD
    SS_ERR_SERVER,    // el servidor rechazo la peticion
    SS_CANCELLED,
    SS_ERR_SAVE,      // no se pudo leer o escribir una partida
    SS_ERR_REDIRECT,  // la direccion manda a otra (casi siempre, a https)
} SsResult;

typedef struct {
    char repo[141], branch[64]; // con GitHub en vez de un servidor: "usuario/repositorio"
    char host[64], device[17], acct[17];
    uint16_t port;
    bool tls;
    uint8_t key[32];
} SsConfig;

typedef struct {
    const SsConfig *cfg;
    char cn[33], sn[33];
    uint32_t count;
} SsSession;

// Formato de server.txt: "SS1 https|http host puerto consola cuenta clave\n"
//                    o   "GH1 usuario/repositorio rama consola cuenta\n" (ver github.h)
bool ssConfigParse(SsConfig *c, const char *text, size_t len);
size_t ssConfigFormat(const SsConfig *c, char *out, size_t cap);
// "saves.midominio.com" -> https; "192.168.1.10" -> http en el 8380. Se puede forzar
// poniendo http:// o https:// delante, y :puerto detras.
bool ssParseAddress(const char *text, SsConfig *c);
void ssFormatAddress(const SsConfig *c, char *out, size_t cap); // lo contrario, en corto

// Codigo del panel web -> identidad.
SsResult ssPair(const char *address, const char *code, const char *name, SsConfig *out);
SsResult ssHello(SsSession *s, const SsConfig *cfg);
void ssClose(void); // la conexion se reutiliza entre peticiones: cerrarla al terminar

typedef bool (*SsSink)(void *ctx, const void *data, uint32_t len);
typedef struct {
    const char *method, *path;
    const char *text;       // cuerpo en memoria, o...
    uintptr_t file;         // ...fichero abierto con plOpenRead
    uint32_t len, maxReply;
    uint8_t sha[32];        // SHA-256 del fichero; solo con `file`
    SsSink sink;            // recibe el cuerpo; no usarlo hasta que ssRequest devuelva SS_OK
    void *ctx;
} SsReq;
SsResult ssRequest(SsSession *s, const SsReq *r, int *status);
const char *ssResultText(SsResult r);
