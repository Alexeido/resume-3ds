#include "savesync.h"

bool ssListContains(const SsGameList *list, uint64_t tid)
{
    for (uint32_t i = 0; i < list->count; i++)
        if (list->ids[i] == tid) return true;
    return false;
}

// Nintendo gave out numbers from two ranges: all but 2 of the 5,200 titles in the lists of its shop are
// in them, and those 2 are modified games. Homebrew takes any number, and few of them fall inside.
bool ssIsOfficial(uint64_t tid)
{
    uint32_t id = (uint32_t)tid >> 8;
    if ((tid >> 32) != 0x00040000u || (tid & 0xFF)) return false;
    switch (id) { case 0x1030: case 0x1927: case 0x1A1E: case 0x1DDB: return false; } // Multidownload, GameYob, mGBA, GYTB
    return (id >= 0x300 && id < 0x1F00) || (id >= 0xF7000 && id < 0xF7180); // the second one: only for New 3DS
}

bool ssListAdd(SsGameList *list, uint64_t tid)
{
    if (!ssIsGameTitle(tid)) return false;
    if (ssListContains(list, tid)) return true;
    if (list->count >= SS_MAX_GAMES) return false;
    list->ids[list->count++] = tid;
    return true;
}

void ssListRemove(SsGameList *list, uint64_t tid)
{
    for (uint32_t i = 0; i < list->count; i++) {
        if (list->ids[i] == tid) {
            list->ids[i] = list->ids[--list->count];
            return;
        }
    }
}

bool ssParseTid(const char *s, size_t len, uint64_t *out)
{
    uint64_t v = 0;
    if (len != 16) return false;
    for (size_t i = 0; i < 16; i++) {
        char c = s[i];
        uint32_t d;
        if (c >= '0' && c <= '9') d = (uint32_t)(c - '0');
        else if (c >= 'a' && c <= 'f') d = (uint32_t)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') d = (uint32_t)(c - 'A' + 10);
        else return false;
        v = (v << 4) | d;
    }
    *out = v;
    return true;
}

void ssFormatTid(uint64_t tid, char out[17])
{
    static const char hex[] = "0123456789ABCDEF";
    for (int i = 15; i >= 0; i--) {
        out[i] = hex[tid & 0xF];
        tid >>= 4;
    }
    out[16] = '\0';
}

static bool isBlank(char c) { return c == ' ' || c == '\t' || c == '\r'; }

void ssListParse(SsGameList *list, const char *text, size_t len)
{
    size_t pos = 0;
    list->count = 0;
    while (pos < len) {
        size_t start = pos, end;
        while (pos < len && text[pos] != '\n') pos++;
        end = pos++;
        for (size_t i = start; i < end; i++)
            if (text[i] == '#') { end = i; break; }
        while (start < end && isBlank(text[start])) start++;
        while (end > start && isBlank(text[end - 1])) end--;
        uint64_t tid;
        if (ssParseTid(text + start, end - start, &tid)) ssListAdd(list, tid);
    }
}

size_t ssListFormat(const SsGameList *list, char *out, size_t cap)
{
    size_t n = 0;
    if (cap < (size_t)list->count * SS_LINE_LEN) return 0;
    for (uint32_t i = 0; i < list->count; i++) {
        char tid[17];
        ssFormatTid(list->ids[i], tid);
        for (int j = 0; j < 16; j++) out[n++] = tid[j];
        out[n++] = '\n';
    }
    return n;
}
