// Games that keep their save in a folder of the SD card, not in the console's own place for it: ports. The save
// is only the files listed here; next to them there are others, such as the game's data, that nobody must touch.
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint64_t tid;
    const char *root;     // no slash at the end
    const char *files[5]; // from the root. "*" is part of a name; "**" at the end, everything below; "!" leaves out
} SsFolder;

const SsFolder *ssFolder(uint64_t tid); // NULL: it saves like any other game
// `path` starts with a slash and is changed to the case of the list: to the SD card it is the same.
bool ssFolderHas(const SsFolder *f, uint16_t *path);   // is this file part of the save?
bool ssFolderLeads(const SsFolder *f, uint16_t *path); // may there be any inside this folder?
