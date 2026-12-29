// Quien puede tocar que partida y cuando. Lo comparten el hilo de avisos y el worker.
#pragma once
#include <3ds.h>

bool gateCanWrite(void);
bool gateTake(u64 tid, bool write); // reserva la partida; mientras, el juego no arranca
void gateDrop(void);
bool gateCancelled(void);
void gateServerAlive(void);  // ha contestado: el juego que espera puede esperar un poco mas
u32 gateEpoch(void);         // cambia cada vez que una aplicacion se abre o se cierra
FS_Archive gateSd(void);
void newsPost(bool show);     // avisa en el menu HOME de lo ultimo que ha cambiado, o lo olvida
void logLine(const char *fmt, ...);
void logV(const char *fmt, __builtin_va_list ap);
