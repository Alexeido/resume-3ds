// Una conexion TCP, con o sin TLS, con plazo y cancelacion. Solo hay una a la vez.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "proto.h"

const char *netFailed(void); // en que paso fallo la ultima conexion, para el registro
// NET_TLS cifra pero no mira quien contesta: para nuestro servidor, que ya firma lo que dice.
// NET_TLS_CHECK comprueba ademas el certificado (roots.h) y que sea el de `host`.
typedef enum { NET_PLAIN, NET_TLS, NET_TLS_CHECK } NetKind;
SsResult netOpen(const char *host, uint16_t port, NetKind kind);
extern bool g_netHold;    // lo que se pregunta no se puede volver a preguntar: no cortar a medias
bool netClockWrong(void); // el certificado no vale por la fecha: la consola no esta en hora
void netClose(void);
bool netIsOpen(void);
SsResult netSend(const void *data, uint32_t len);
SsResult netFlush(void);                                 // antes de esperar respuesta
SsResult netRecv(void *buf, uint32_t cap, uint32_t *got); // got = 0: el otro lado cerro
