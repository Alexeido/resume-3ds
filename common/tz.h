// Cities and their official time, with daylight saving.
#pragma once
#include <stdint.h>

typedef struct { const char *zone, *name; int16_t minutes; uint8_t rule; } TzCity; // minutes: in winter
extern const TzCity tzCities[];
extern const int tzCount;
int64_t tzDays(int y, int m, int d);             // days since 1970
int tzFind(const char *zone);                    // -1 if not found
int32_t tzOffset(int city, int64_t utc);         // seconds to add to UTC time
