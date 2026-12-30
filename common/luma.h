// Whether our pm works with a Luma that came out after this Resume.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "proto.h"

// Versions are like the kernel's: LUMA_VERSION (luma_versions.h).
void lumaText(uint32_t v, char out[16]);                      // "13.5", "13.3.3"
SsResult lumaAsk(uint32_t v, bool *same, int *status);        // asks GitHub whether it has the same pm as the last one we know
bool lumaApproved(uint32_t v);                                // it was asked already, and it has
bool lumaApprove(uint32_t v);                                 // writes it down for pm, which reads it when booting
uint32_t lumaLast(void);                                      // the newest one that works
void lumaWatch(void);                                         // once a week: is there a new one? With plNews if it wouldn't work
