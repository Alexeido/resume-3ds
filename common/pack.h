// Una partida entera en un solo fichero.
//   cabecera (32): "SSPK", u32 version=1, u64 title id, u32 tiene_valor_seguro,
//                  u16 carpetas y u16 ficheros con que se creo (bit 15: datos duplicados; 0: no se sabe), u64 valor
//   entradas:      u8 tipo (1 fichero, 2 carpeta, 0 fin), u8 0, u16 bytes de ruta, u32 tamano, ruta UTF-16, datos
// La huella es el XOR del SHA-256 de cada entrada: no depende del orden de los ficheros.
#pragma once
#include "plat.h"

typedef struct {
    uint8_t digest[32]; // contenido
    uint8_t sha[32];    // fichero completo (solo si se escribe)
    uint32_t size;
    uint32_t files, dirs;
    PlFormat format;
} PackInfo;

// `out` NULL: solo calcula la huella. PL_ERR ante cualquier duda: nunca un paquete a medias.
PlStatus packCreate(uint64_t tid, const char *out, PackInfo *info);
// Comprueba entero el paquete de la SD antes de fiarse de el.
bool packCheck(uint64_t tid, const char *path, PackInfo *info);
// Sustituye la partida. *touched dice si pudo quedar algo cambiado.
PlStatus packApply(uint64_t tid, const char *path, bool *touched);

extern uint8_t g_io[16384]; // bufer unico de E/S; el motor usa un solo hilo
