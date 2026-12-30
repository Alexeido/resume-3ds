"""Checks the module headers before packaging them."""
import struct, sys


def unlz(b):
    """The compressed code of an ExeFS (backwards LZSS)."""
    a, extra = struct.unpack("<II", b[-8:])
    out, i, stop = bytearray(b) + bytearray(extra), len(b) - (a >> 24), len(b) - (a & 0xFFFFFF)
    o = len(out)
    while i > stop:
        i -= 1
        c = out[i]
        for k in range(8):
            if i <= stop:
                break
            if c & (0x80 >> k):
                i -= 2
                v = out[i] | out[i + 1] << 8
                for _ in range((v >> 12) + 3):
                    o -= 1
                    out[o] = out[o + (v & 0xFFF) + 3]
            else:
                o -= 1
                i -= 1
                out[o] = out[i]
    return bytes(out)


def layout(cxi, elf, padded):
    """Each segment must be where the module's loader is going to look for it."""
    at = struct.unpack_from("<I", cxi, 0x1A0)[0] * 0x200
    off, size = struct.unpack_from("<II", cxi, at + 8)
    code = cxi[at + 0x200 + off:][:size]
    if cxi[0x20D] & 1:
        code = unlz(code)
    pos = 0
    for i in range(struct.unpack_from("<H", elf, 44)[0]):
        kind, foff, va, _, fsize = struct.unpack_from("<5I", elf, struct.unpack_from("<I", elf, 28)[0] + 32 * i)
        if kind != 1:
            continue
        o = va - 0x100000 if padded else pos
        if code[o:o + fsize] != elf[foff:foff + fsize]:
            return False
        pos += fsize
    return True


# What FS requires for each thing: one bit of each mask is enough (3dbrew, Filesystem services).
# The emulator doesn't check it, so it only shows on a console.
SD, SAVES, SECURE, TITLES, ROOT = 0x8E, 0x6, 0x121004, 0x1005, 0x100D
ACCESS = {"savesync.cxi": (SD, SAVES, SECURE, TITLES, ROOT), "clock.cxi": (SD,)}

EXPECT = {
    "savesync.cxi": (0x00040130005A5C02, b"SAVESYNC-SYS", b"savesync"),
    "clock.cxi": (0x00040130005A5E02, b"SAVESYNC-CLK", b"ssclock"),
    "pm-13.4.cxi": (0x0004013000001202, b"SAVESYNC-PM1304", b"pm"),
    "pm-13.5.cxi": (0x0004013000001202, b"SAVESYNC-PM1305", b"pm"),
}
for name, (tid, product, title) in EXPECT.items():
    d = open(f"{sys.argv[1]}/{name}", "rb").read()
    e = d[0x200:]
    flags = [struct.unpack_from("<I", e, 0x370 + 4 * i)[0] for i in range(28)]
    memtype = [(c >> 8) & 0xF for c in flags if c >> 23 == 0b111111110]
    prio = e[0x20F]
    checks = {
        "magic": d[0x100:0x104] == b"NCCH",
        "size": struct.unpack_from("<I", d, 0x104)[0] * 0x200 == len(d) <= 0x80000,
        "product": d[0x150:0x160].rstrip(b"\0") == product,
        "title": e[:8].rstrip(b"\0") == title,
        "tid": struct.unpack_from("<Q", e, 0x200)[0] == tid,
        "core version": struct.unpack_from("<I", e, 0x208)[0] == 2,
        "priority": 24 <= prio <= 63,
        "memtype BASE": memtype == [3],
        "FS access": all(struct.unpack_from("<I", e, 0x248)[0] & m for m in ACCESS.get(name, ())),
    }
    module = not name.startswith("pm-")
    if name == "savesync.cxi":  # sleep: a timer that can't be made would leave the console awake
        calls = {(c >> 24 & 7) * 24 + b for c in flags if c >> 27 == 0b11110 for b in range(24) if c >> b & 1}
        checks["timers"] = {26, 27} <= calls
    elf = f"{sys.argv[1]}/../{name[:-4]}.elf" if module else f"{sys.argv[1]}/../luma-{name[3:-4]}/sysmodules/pm/pm.elf"
    checks["layout"] = layout(d, open(elf, "rb").read(), module)
    bad = [k for k, ok in checks.items() if not ok]
    if bad:
        sys.exit(f"{name}: BAD {bad} (priority {prio})")
    print(f"{name}: OK (priority {prio}, {len(d)} bytes)")
