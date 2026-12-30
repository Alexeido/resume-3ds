"""Checks the .cia: identity, permissions the app needs, icon, banner and romfs."""
import pathlib, struct, sys

d = open(sys.argv[1], "rb").read()
al = lambda x: (x + 63) & ~63
head, _, _, cert, tik, tmd, meta, size = struct.unpack_from("<IHHIIIIQ", d)
o = al(al(al(al(head) + cert) + tik) + tmd)
c = d[o:o + size]
e = c[0x200:0xA00]
calls = set()
for i in range(28):
    v = struct.unpack_from("<I", e, 0x370 + 4 * i)[0]
    if v >> 27 == 0b11110:
        calls |= {(v >> 24 & 7) * 24 + b for b in range(24) if v >> b & 1}
caps = struct.unpack_from("<28I", e, 0x370)
# Address ranges come in pairs: start (its bit 20: read only) and end, in pages.
maps, i = [], 0
while i < 27:
    if caps[i] >> 21 == caps[i + 1] >> 21 == 0x7FC:
        maps.append(((caps[i] & 0xFFFFF) << 12, (caps[i + 1] & 0xFFFFF) << 12, bool(caps[i] >> 20 & 1)))
        i += 1
    i += 1
services = {e[0x250 + 8 * i:0x258 + 8 * i].rstrip(b"\0").decode() for i in range(34)} - {""}
exefs = struct.unpack_from("<I", c, 0x1A0)[0] * 0x200
sections = {c[exefs + 16 * i:exefs + 16 * i + 8].rstrip(b"\0").decode() for i in range(8)} - {""}
# What FS requires for each thing: one bit of each mask is enough (3dbrew, Filesystem services).
# The emulator doesn't check it, so it only shows on a console.
SD, SAVES, SECURE, TITLES, ROOT = 0x8E, 0x6, 0x121004, 0x1005, 0x100D
checks = {
    "FS access": all(struct.unpack_from("<I", e, 0x248)[0] & m for m in (SD, SAVES, SECURE, TITLES, ROOT)),
    "magic": c[0x100:0x104] == b"NCCH",
    "tid": struct.unpack_from("<Q", c, 0x118)[0] == struct.unpack_from("<Q", e, 0x200)[0] == 0x00040000005A5D00,
    "svc": {43, 45, 51, 101} <= calls,
    # The sound chip's memory, to write: without it the music crashes the console.
    "dsp memory": any(a <= 0x1FF00000 and b >= 0x1FF80000 and not ro for a, b, ro in maps),
    "services": {"dsp::DSP", "fs:USER", "am:u", "am:net", "soc:U", "ps:ps", "cfg:u", "APT:U", "ptm:u", "ndm:u"} <= services,
    "exefs": {".code", "icon", "banner"} <= sections,
    "romfs": struct.unpack_from("<I", c, 0x1B4)[0] > 0,
}
bad = [k for k, ok in checks.items() if not ok]
if bad:
    sys.exit(f"cia: BAD {bad} maps={[(hex(a), hex(b), ro) for a, b, ro in maps]} svc={sorted(calls)} services={services} exefs={sections}")
v = struct.unpack_from(">H", d, al(al(al(head) + cert) + tik) + 0x140 + 0x9C)[0]
print(f"cia: OK (version {v >> 10}.{v >> 4 & 63}.{v & 15}, {len(d)} bytes)")
if len(sys.argv) > 2 and sys.argv[2] != f"{v >> 10}.{v >> 4 & 63}.{v & 15}":
    sys.exit(f"cia: BAD version, expected {sys.argv[2]}")
# The romfs has to be the one of this build: with another one, the console gets the wrong modules.
if len(sys.argv) > 3:
    wrong = [f.name for f in pathlib.Path(sys.argv[3]).rglob("*") if f.is_file() and f.read_bytes() not in c]
    if wrong:
        sys.exit(f"cia: BAD romfs, these are not the ones inside: {wrong}")
