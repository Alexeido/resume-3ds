// Respuestas HTTP/1.1 sobre la conexion de net.c. Lo usan proto.c y github.c.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "proto.h"

#define SS_AGENT "SaveSync/1.0" // Cloudflare y GitHub rechazan peticiones sin User-Agent

typedef struct { int status; bool chunked, close; char sha[65], mac[65], date[32]; } Head;
SsResult httpHead(Head *h);
// Siguiente trozo del cuerpo, venga con longitud o a trozos (chunked). *got = 0: fin.
SsResult httpBody(const void **data, uint32_t *got);
