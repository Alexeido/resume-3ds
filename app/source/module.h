// Instalar, arrancar y hablar con los sysmodules.
#pragma once
#include <3ds.h>
#include "proto.h"

extern bool g_running, g_autoOn;

void moduleRefresh(void);
bool moduleRunning(void);
bool moduleUpdate(void);                    // si ya estaba instalado y esta app trae otro: true
bool moduleStart(char *msg, size_t cap);   // msg: que ha pasado, para ensenarlo
bool moduleSetAuto(char *msg, size_t cap); // cambia el arranque automatico
void moduleReload(void);                   // la lista o el servidor han cambiado

// Arrancar el modulo y hablar con el, en un hilo aparte: si no contesta, la app no se para.
typedef enum { MOD_NONE, MOD_BUSY, MOD_DONE, MOD_STUCK } ModState;
typedef struct { bool sync, ok; SsResult result; char msg[200]; } ModReply;
bool moduleAsk(bool sync);                 // sync: ademas pide una vuelta y espera a que acabe
ModState modulePoll(ModReply *out);        // MOD_DONE y MOD_STUCK salen una sola vez
void moduleLeave(void);                    // no esperar mas

// El reloj, que es otro sysmodule (clock/).
int clockCity(void);                               // indice en tzCities; -1: desactivado
bool clockSet(int city, char *msg, size_t cap);    // -1 lo quita
bool clockNow(char *msg, size_t cap);              // arranca; el resultado se mira con clockLast
bool clockLast(u32 *when, s32 *off, bool *ok);     // off: segundos que iba atrasada
