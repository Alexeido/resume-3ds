"""Comprueba el .cia: identidad, permisos que la app necesita, icono, banner y romfs."""
import struct, sys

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
services = {e[0x250 + 8 * i:0x258 + 8 * i].rstrip(b"\0").decode() for i in range(34)} - {""}
exefs = struct.unpack_from("<I", c, 0x1A0)[0] * 0x200
sections = {c[exefs + 16 * i:exefs + 16 * i + 8].rstrip(b"\0").decode() for i in range(8)} - {""}
# Lo que FS pide para cada cosa: basta un bit de cada mascara (3dbrew, Filesystem services).
# El emulador no lo comprueba, asi que solo se nota en una consola.
SD, SAVES, SECURE, TITLES, ROOT = 0x8E, 0x6, 0x121004, 0x1005, 0x100D
checks = {
    "permisos de FS": all(struct.unpack_from("<I", e, 0x248)[0] & m for m in (SD, SAVES, SECURE, TITLES, ROOT)),
    "magic": c[0x100:0x104] == b"NCCH",
    "tid": struct.unpack_from("<Q", c, 0x118)[0] == struct.unpack_from("<Q", e, 0x200)[0] == 0x00040000005A5D00,
    "svc": {43, 45, 51, 101} <= calls,
    "servicios": {"fs:USER", "am:u", "soc:U", "ps:ps", "cfg:u", "APT:U", "ptm:u", "ndm:u"} <= services,
    "exefs": {".code", "icon", "banner"} <= sections,
    "romfs": struct.unpack_from("<I", c, 0x1B4)[0] > 0,
}
bad = [k for k, ok in checks.items() if not ok]
if bad:
    sys.exit(f"cia: MAL {bad} svc={sorted(calls)} servicios={services} exefs={sections}")
print(f"cia: OK ({len(d)} bytes)")
