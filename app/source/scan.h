// Read a QR code with the outer camera. Camera and decoding run on a separate thread.
#pragma once
#include <3ds.h>

bool scanStart(void);
void scanStop(void);
void scanDraw(void);                      // what the camera sees, on the whole top screen
bool scanGot(char *out, size_t cap);      // true once, when it has read one
Result scanError(void);                   // non-zero: the camera won't start
