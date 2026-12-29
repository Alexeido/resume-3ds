// plRandom para la consola. Lo usan el modulo y la app.
#include <3ds.h>
#include "plat.h"
#include "sha256.h"

void plRandom(uint8_t out[32])
{
    // El generador del sistema; lo demas solo es por si no estuviera. Quien llama tiene
    // puesto srvSetBlockingPolicy(true), para no quedarse esperando al servicio.
    static struct { u8 sys[32], prev[32]; u64 tick, time; } v;
    Sha256 c;
    if (R_SUCCEEDED(psInit())) {
        PS_GenerateRandomBytes(v.sys, sizeof(v.sys));
        psExit();
    }
    v.tick = svcGetSystemTick();
    v.time = osGetTime();
    sha256Init(&c);
    sha256Update(&c, &v, sizeof(v));
    sha256Final(&c, out);
    sha256Init(&c);
    sha256Update(&c, "siguiente", 9);
    sha256Update(&c, &v, sizeof(v));
    sha256Final(&c, v.prev);
}
