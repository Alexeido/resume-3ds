// Icons of official games from 3dsdb, a public database on GitHub, so that nobody has to upload them.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "net.h"

bool dbLoad(const char *path);  // the list of what it has: app/art/icondb.py
bool dbHas(uint64_t tid);
// 48x48 in RGB565 and 8x8 blocks, as the console keeps them. *status = 200 if it has arrived. The connection
// stays open for the next one: dbClose before talking to anybody else.
SsResult dbIcon(uint64_t tid, uint16_t out[48 * 48], int *status);
void dbClose(void);
bool dbDecode(const void *jpg, uint32_t len, uint16_t out[48 * 48]);
