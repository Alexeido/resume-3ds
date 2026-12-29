// Ciudades y su hora oficial, con el cambio de verano.
#pragma once
#include <stdint.h>

typedef struct { const char *zone, *name; int16_t minutes; uint8_t rule; } TzCity; // minutes: en invierno
extern const TzCity tzCities[];
extern const int tzCount;
int64_t tzDays(int y, int m, int d);             // dias desde 1970
int tzFind(const char *zone);                    // -1 si no esta
int32_t tzOffset(int city, int64_t utc);         // segundos que hay que sumar a la hora UTC
