#include "../common/folder.h"
#include "../common/savesync.h"
#include "../common/proto.h"
#include "../common/sha256.h"
#include "../common/tz.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// 'f' part of the save, 'd' a folder that may have some inside, '-' neither. `back`: how the path comes out.
static char kind(uint64_t tid, const char *path, char *back)
{
    uint16_t p[200], q[200];
    size_t n = 0;
    do p[n] = q[n] = (uint8_t)path[n]; while (path[n++]);
    const SsFolder *f = ssFolder(tid);
    assert(f);
    bool has = ssFolderHas(f, p), leads = ssFolderLeads(f, q);
    if (back) for (size_t i = 0; i < n; i++) back[i] = (char)p[i];
    return has && !leads ? 'f' : leads && !has ? 'd' : has ? '*' : '-';
}

static void folders(void)
{
    enum { TP = 0x0D051000, WW = 0x0D053000, ALTTP = 0x05A13E00, TMC = 0x05A22D00, MK = 0x05A27000, STAR = 0x05F58B00, DOOM = 0x05A2D000,
           WORMS = 0x0F3D5700, RV = 0x0FE7CB00, SM = 0x0F536500, MUTINY = 0x0F4D1100 };
    static const struct { uint32_t low; const char *path; char kind; } t[] = {
        {TP, "/EUR/Card A/01-GZ2P-gczelda2.gci", 'f'}, {TP, "/EUR", 'd'}, {TP, "/EUR/Card A", 'd'}, {TP, "/EUR/Card B", '-'}, {TP, "/EURO", '-'},
        {TP, "/EUR/Card A/01-GZ2P-gczelda2.gci.backup", '-'}, {TP, "/data.twilight", '-'}, {TP, "/EUR/Card A/01-GZ2P-gczelda2.gci/x", '-'},
        {TP, "/01-GZ2P-gczelda2.gci", '-'}, {TP, "/USA/Card A/01-GZ2P-gczelda2.gci", '-'}, {TP, "/", '-'}, {TP, "EUR", '-'},
        {WW, "/USA/Card A/01-GZLE-gczelda.gci", 'f'}, {WW, "/memorycard-pal.gci", 'f'}, {WW, "/data.waker", '-'}, {WW, "/survey0.gci", '-'}, {WW, "/tour", '-'},
        {ALTTP, "/saves", 'd'}, {ALTTP, "/saves/us/sram.dat", '*'}, {ALTTP, "/saves/ref/x.sav", '-'}, {ALTTP, "/saves/ref", '*'}, {ALTTP, "/zelda3.ini", '-'},
        {ALTTP, "/saves/reference/x", '*'}, {ALTTP, "/savesx/a", '-'},
        {TMC, "/tmc.sav", 'f'}, {TMC, "/tmc_eu.sav", 'f'}, {TMC, "/tmc_eu_rando.sav", 'f'}, {TMC, "/tmc.sav.bak", '-'}, {TMC, "/tmc.gba", '-'}, {TMC, "/tm.sav", '-'},
        {MK, "/eeprom.bin", 'f'}, {MK, "/mk64.o2r", '-'}, {STAR, "/autosave-ex-old3ds.bin", 'f'}, {STAR, "/starfox-ex.srm.tmp", '-'}, {STAR, "/options.cfg", '-'},
        {DOOM, "/saves/save0.zds", '*'}, {DOOM, "/legend-of-doom.ini", '-'}, {WORMS, "/card", 'd'}, {WORMS, "/card/WORMS3D.meta", 'f'}, {WORMS, "/data.w3d", '-'},
        {RV, "/Mario Clash.ram", '*'}, {RV, "/Mario Clash.vb", 'd'}, {RV, "/sub", 'd'}, {RV, "/sub/x.ram", 'f'}, {RV, "/sub/sub/x.ram", '-'}, {RV, "/sub/x.vb", '-'},
        {SM, "/game.sav", 'f'}, {SM, "/save-probe.sav", '-'}, {MUTINY, "/mutiny.sav", 'f'}, {MUTINY, "/mutiny.savx", '-'},
    };
    char back[200];
    for (size_t i = 0; i < sizeof(t) / sizeof(*t); i++)
        if (kind(0x0004000000000000ULL | t[i].low, t[i].path, NULL) != t[i].kind) { printf("%s: not %c\n", t[i].path, t[i].kind); exit(1); }
    // The SD card doesn't tell capital letters apart: always written the same way, or it would look like a change.
    assert(kind(0x000400000D051000ULL, "/eur/CARD A/01-gz2p-GCZELDA2.GCI", back) == 'f' && !strcmp(back, "/EUR/Card A/01-GZ2P-gczelda2.gci"));
    assert(kind(0x0004000005A22D00ULL, "/TMC_Ana.SAV", back) == 'f' && !strcmp(back, "/tmc_Ana.sav"));
    assert(!ssFolder(0x0004000000125600ULL) && !ssFolder(0));
}

int main(int argc, char **argv)
{
    if (argc == 2 && !strcmp(argv[1], "tz")) { // each line: zone and UTC time -> offset
        char zone[64];
        long long t;
        while (scanf("%63s %lld", zone, &t) == 2) printf("%d\n", tzFind(zone) < 0 ? 1 : (int)tzOffset(tzFind(zone), t));
        return 0;
    }

    static SsGameList l, m;
    static char buf[SS_GAMES_MAX_BYTES];
    const char *t = "# elegidos\r\n0004000000055D00\r\n  0004000000055d00  # repetido\n"
                    "0004001000022400\n"      // camera (system): left out
                    "0004000E00055D00\n"      // update: left out
                    "basura\n00040000\n\n000400000011C400";
    ssListParse(&l, t, strlen(t));
    assert(l.count == 2);
    assert(ssListContains(&l, 0x0004000000055D00ULL) && ssListContains(&l, 0x000400000011C400ULL));

    size_t n = ssListFormat(&l, buf, sizeof buf);
    assert(n == 2 * SS_LINE_LEN);
    ssListParse(&m, buf, n);
    assert(m.count == 2 && m.ids[0] == l.ids[0] && m.ids[1] == l.ids[1]);
    assert(ssListFormat(&l, buf, n - 1) == 0);

    // Majora's Mask 3D, Animal Crossing and Xenoblade; ports, a GBA game made into a title, tools and an update.
    assert(ssIsOfficial(0x0004000000125600ULL) && ssIsOfficial(0x0004000000086400ULL) && ssIsOfficial(0x000400000F700000ULL));
    static const uint64_t home[] = {0x000400000D051000ULL, 0x000400000F4B5700ULL, 0x000400000F800100ULL, 0x000400000EC10000ULL,
                                    0x0004000003DF1000ULL, 0x00040000001A1E00ULL, 0x0004000000125601ULL, 0x0004000E00125600ULL};
    for (size_t i = 0; i < sizeof(home) / sizeof(*home); i++) assert(!ssIsOfficial(home[i]));

    ssListRemove(&l, 0x0004000000055D00ULL);
    ssListRemove(&l, 0x1234);
    assert(l.count == 1 && !ssListContains(&l, 0x0004000000055D00ULL));

    l.count = 0;
    for (uint64_t i = 0; i < SS_MAX_GAMES; i++) assert(ssListAdd(&l, 0x0004000000000000ULL + i));
    assert(!ssListAdd(&l, 0x0004000000FFFF00ULL));
    assert(ssListAdd(&l, 0x0004000000000000ULL));       // it was already there
    n = ssListFormat(&l, buf, sizeof buf);
    assert(n == SS_MAX_GAMES * SS_LINE_LEN && n <= SS_GAMES_MAX_BYTES);
    ssListParse(&m, "", 0);
    assert(m.count == 0);
    // Official vectors: FIPS 180-2 and RFC 4231 (cases 2 and 6).
    uint8_t h[32], key[131];
    char hex[65];
    Sha256 c;
    sha256Init(&c); sha256Update(&c, "abc", 3); sha256Final(&c, h); toHex(h, 32, hex);
    assert(!strcmp(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
    const char *two = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    sha256Init(&c);
    for (const char *q = two; *q; q++) sha256Update(&c, q, 1);
    sha256Final(&c, h); toHex(h, 32, hex);
    assert(!strcmp(hex, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"));
    hmacSha256((const uint8_t *)"Jefe", 4, "what do ya want for nothing?", 28, h); toHex(h, 32, hex);
    assert(!strcmp(hex, "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843"));
    memset(key, 0xaa, sizeof key);
    hmacSha256(key, 131, "Test Using Larger Than Block-Size Key - Hash Key First", 54, h); toHex(h, 32, hex);
    assert(!strcmp(hex, "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54"));
    // Addresses: what is typed -> how it connects -> how it is shown again.
    static const struct { const char *in, *host, *back; int port, tls; } ad[] = {
        {"192.168.1.10", "192.168.1.10", "192.168.1.10", 8380, 0},
        {"192.168.1.10:9000", "192.168.1.10", "192.168.1.10:9000", 9000, 0},
        {"saves.ejemplo.com", "saves.ejemplo.com", "saves.ejemplo.com", 443, 1},
        {" https://saves.ejemplo.com/algo ", "saves.ejemplo.com", "saves.ejemplo.com", 443, 1},
        {"HTTP://saves.ejemplo.com", "saves.ejemplo.com", "http://saves.ejemplo.com", 80, 0},
        {"saves.ejemplo.com:8443", "saves.ejemplo.com", "http://saves.ejemplo.com:8443", 8443, 0},
        {"https://saves.ejemplo.com:8443", "saves.ejemplo.com", "https://saves.ejemplo.com:8443", 8443, 1},
        {"nas.local", "nas.local", "nas.local", 8380, 0},
        {"https://10.0.0.2", "10.0.0.2", "https://10.0.0.2", 443, 1},
    };
    for (unsigned i = 0; i < sizeof ad / sizeof *ad; i++) {
        SsConfig a = {0}, b = {0};
        char out[96];
        assert(ssParseAddress(ad[i].in, &a));
        assert(!strcmp(a.host, ad[i].host) && a.port == ad[i].port && a.tls == ad[i].tls);
        ssFormatAddress(&a, out, sizeof out);
        if (strcmp(out, ad[i].back)) { printf("%s -> %s\n", ad[i].in, out); return 1; }
        assert(ssParseAddress(out, &b) && a.port == b.port && a.tls == b.tls && !strcmp(a.host, b.host));
    }
    SsConfig junk;
    assert(!ssParseAddress("", &junk) && !ssParseAddress("https://", &junk) && !ssParseAddress("a:0", &junk) &&
           !ssParseAddress("a:99999", &junk) && !ssParseAddress("a\r\nX: y", &junk) && !ssParseAddress("a/../b?c d", &junk) == 0);
    folders();
    puts("common: OK");
    return 0;
}
