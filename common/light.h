#pragma once
// The notification light: how each console wants it while something is being uploaded, downloaded or written.
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define LIGHT_COLORS 8
typedef enum { LIGHT_BREATH, LIGHT_BLINK, LIGHT_NONE, LIGHT_MODES } LightMode;
typedef struct { uint8_t color, mode; } Light; // all zeros: turquoise, breathing

Light lightParse(const char *text, size_t len);      // SS_LIGHT_FILE: "purple breath"; the usual one if it can't be read
size_t lightFormat(Light l, char *out, size_t cap);

// What the light is given, 100 bytes. NULL if it is not wanted.
const uint8_t *lightOn(Light l);    // over and over: it stays like that until it gets another
const uint8_t *lightRound(Light l); // only once around, to show it
const uint8_t *lightDone(Light l);  // a single pulse, a bit brighter
const uint8_t *lightOff(void);
void lightSend(const uint8_t *table);
