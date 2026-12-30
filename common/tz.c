#include "tz.h"
#include <string.h>

enum { FIXED, EU, US, CHILE, AUSTRALIA };
const TzCity tzCities[] = {
    {"Europe/Madrid", "Madrid", 60, EU},
    {"Atlantic/Canary", "Canarias", 0, EU},
    {"Europe/Lisbon", "Lisboa", 0, EU},
    {"Europe/London", "London", 0, EU},
    {"Europe/Paris", "Paris", 60, EU},
    {"Europe/Rome", "Roma", 60, EU},
    {"Europe/Berlin", "Berlin", 60, EU},
    {"Europe/Athens", "Athens", 120, EU},
    {"America/Mexico_City", "Ciudad de México", -360, FIXED},
    {"America/Guatemala", "Guatemala", -360, FIXED},
    {"America/Costa_Rica", "San José, Costa Rica", -360, FIXED},
    {"America/Panama", "Panamá", -300, FIXED},
    {"America/Bogota", "Bogotá", -300, FIXED},
    {"America/Lima", "Lima", -300, FIXED},
    {"America/Guayaquil", "Guayaquil", -300, FIXED},
    {"America/Caracas", "Caracas", -240, FIXED},
    {"America/La_Paz", "La Paz", -240, FIXED},
    {"America/Santo_Domingo", "Santo Domingo", -240, FIXED},
    {"America/Puerto_Rico", "Puerto Rico", -240, FIXED},
    {"America/Santiago", "Santiago de Chile", -240, CHILE},
    {"America/Argentina/Buenos_Aires", "Buenos Aires", -180, FIXED},
    {"America/Montevideo", "Montevideo", -180, FIXED},
    {"America/Sao_Paulo", "São Paulo", -180, FIXED},
    {"America/New_York", "New York", -300, US},
    {"America/Chicago", "Chicago", -360, US},
    {"America/Denver", "Denver", -420, US},
    {"America/Los_Angeles", "Los Angeles", -480, US},
    {"Asia/Tokyo", "Tokyo", 540, FIXED},
    {"Australia/Sydney", "Sydney", 600, AUSTRALIA},
};
const int tzCount = sizeof(tzCities) / sizeof(*tzCities);

// The change is the first Sunday from that day on, at that winter time (or UTC, in Europe).
static const struct { uint8_t m1, d1; int8_t h1; uint8_t m2, d2; int8_t h2; } s_rules[] = {
    [EU] = {3, 25, 1, 10, 25, 1}, [US] = {3, 8, 2, 11, 1, 1}, [CHILE] = {9, 2, 0, 4, 2, -1}, [AUSTRALIA] = {10, 1, 2, 4, 1, 2},
};

int64_t tzDays(int y, int m, int d)
{
    y -= m <= 2;
    int era = y / 400, yoe = y - era * 400;
    int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    return (int64_t)era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
}

static int64_t change(int y, int m, int d, int h)
{
    int64_t n = tzDays(y, m, d);
    n += (10 - n % 7) % 7; // 1970-01-01 was a Thursday
    return n * 86400 + h * 3600;
}

int tzFind(const char *zone)
{
    for (int i = 0; i < tzCount; i++) if (strcmp(tzCities[i].zone, zone) == 0) return i;
    return -1;
}

int32_t tzOffset(int city, int64_t utc)
{
    const TzCity *c = &tzCities[city];
    int32_t std = c->minutes * 60;
    if (c->rule == FIXED) return std;
    int64_t t = c->rule == EU ? utc : utc + std;
    int y = 1970 + (int)(t / 31556952);
    while (t >= tzDays(y + 1, 1, 1) * 86400) y++;
    while (t < tzDays(y, 1, 1) * 86400) y--;
    int64_t on = change(y, s_rules[c->rule].m1, s_rules[c->rule].d1, s_rules[c->rule].h1);
    int64_t off = change(y, s_rules[c->rule].m2, s_rules[c->rule].d2, s_rules[c->rule].h2);
    int summer = on < off ? t >= on && t < off : t >= on || t < off;
    return std + (summer ? 3600 : 0);
}
