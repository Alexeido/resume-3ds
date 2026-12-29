// plSaveUnused decide si se puede dar formato a una partida: no puede equivocarse.
// Con ficheros en la linea de comandos, dice de cada uno si esta sin estrenar.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <3ds.h>
#include "plat.h"

static const char *s_path;
static FILE *s_f;
static char s_asked[400];

FS_Path fsMakePath(int type, const char *p) { return (FS_Path){type, 0, p}; }
Result FSUSER_GetSdmcCtrRootPath(u8 *out, u32 len) { (void)len; const char *r = "/Nintendo 3DS/ID0/ID1"; u16 *o = (u16 *)out; while ((*o++ = (u16)*r++)); return 0; }
Result FSUSER_OpenArchive(FS_Archive *a, int id, FS_Path p) { (void)p; assert(id == ARCHIVE_SDMC); *a = 1; return 0; }
Result FSUSER_CloseArchive(FS_Archive a) { (void)a; return 0; }
Result FSUSER_ControlArchive(FS_Archive a, int act, void *in, u32 n, void *out, u32 m) { (void)a; (void)act; (void)in; (void)n; (void)out; (void)m; return -1; }
Result FSUSER_OpenFile(Handle *f, FS_Archive a, FS_Path p, u32 flags, u32 attr)
{
    (void)a; (void)flags; (void)attr;
    for (u32 i = 0; i < p.size / 2; i++) s_asked[i] = (char)((const u16 *)p.data)[i];
    s_f = fopen(s_path, "rb");
    *f = 1;
    return s_f ? 0 : (Result)0xC8804478; // FS no encontrado
}
Result FSFILE_GetSize(Handle f, u64 *size) { (void)f; fseek(s_f, 0, SEEK_END); *size = (u64)ftell(s_f); return 0; }
Result FSFILE_Read(Handle f, u32 *got, u64 off, void *b, u32 len) { (void)f; fseek(s_f, (long)off, SEEK_SET); *got = (u32)fread(b, 1, len, s_f); return 0; }
Result FSFILE_Close(Handle f) { (void)f; fclose(s_f); return 0; }
u64 osGetTime(void) { return 0; }

static bool with(u32 size, int fill, long mark, int value)
{
    u8 *b = malloc(size);
    memset(b, fill, size);
    for (u32 i = 0; i < 32 && i < size; i++) b[i] = (u8)(i * 37 + 1);
    if (mark >= 0) b[mark] = (u8)value;
    FILE *f = fopen(s_path, "wb");
    fwrite(b, 1, size, f);
    fclose(f);
    free(b);
    return plSaveUnused(0x0004000000125600);
}

int main(int argc, char **argv)
{
    for (int i = 1; i < argc; i++) { s_path = argv[i]; printf("%s %s\n", plSaveUnused(1) ? "SIN ESTRENAR" : "partida     ", s_path); }
    if (argc > 1) return 0;
    char tmp[] = "/tmp/savesync-unused-XXXXXX";
    int fd = mkstemp(tmp);
    assert(fd >= 0);
    s_path = tmp;
    static const u32 sizes[] = {131072, 196608, 524288, 1048576, 52428800};
    for (u32 i = 0; i < 5; i++) {
        assert(with(sizes[i], 0xFF, -1, 0) && with(sizes[i], 0, -1, 0));
        assert(!with(sizes[i], 0x41, -1, 0));
        assert(!with(sizes[i], 0xFF, 32, 0) && !with(sizes[i], 0xFF, 0x100, 'D') && !with(sizes[i], 0, 0x1234, 1));
        assert(!with(sizes[i], 0xFF, (long)sizes[i] - 1, 0));
    }
    assert(strcmp(s_asked, "/Nintendo 3DS/ID0/ID1/title/00040000/00125600/data/00000001.sav") == 0);
    assert(!with(0, 0, -1, 0) && !with(40, 0xFF, -1, 0));
    remove(tmp);
    assert(plSaveUnused(1)); // ni siquiera hay fichero
    puts("sin estrenar: OK");
    return 0;
}
