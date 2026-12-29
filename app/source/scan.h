// Leer un codigo QR con la camara de fuera. La camara y la lectura van en un hilo aparte.
#pragma once
#include <3ds.h>

bool scanStart(void);
void scanStop(void);
void scanDraw(void);                      // lo que ve la camara, en toda la pantalla de arriba
bool scanGot(char *out, size_t cap);      // true una vez, cuando ha leido uno
Result scanError(void);                   // distinto de 0: la camara no arranca
