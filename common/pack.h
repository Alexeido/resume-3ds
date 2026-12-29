// A whole save in a single file.
//   header (32): "SSPK", u32 version=1, u64 title id, u32 has_secure_value,
//                  u16 folders and u16 files it was created with (bit 15: duplicated data; 0: unknown), u64 value
//   entries:       u8 type (1 file, 2 folder, 0 end), u8 0, u16 path bytes, u32 size, UTF-16 path, data
// The fingerprint is the XOR of each entry's SHA-256: it doesn't depend on the file order.
#pragma once
#include "plat.h"

typedef struct {
    uint8_t digest[32]; // contents
    uint8_t sha[32];    // whole file (only when written)
    uint32_t size;
    uint32_t files, dirs;
    PlFormat format;
} PackInfo;

// `out` NULL: only computes the fingerprint. PL_ERR if in any doubt: never a partial package.
PlStatus packCreate(uint64_t tid, const char *out, PackInfo *info);
// Checks the whole package on the SD card before trusting it.
bool packCheck(uint64_t tid, const char *path, PackInfo *info);
// Replaces the save. *touched tells whether anything may have been changed.
PlStatus packApply(uint64_t tid, const char *path, bool *touched);

extern uint8_t g_io[16384]; // single I/O buffer; the engine uses only one thread
