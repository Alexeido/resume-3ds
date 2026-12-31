"""What the tests of the PC program share."""
import struct


def rom(tid, name, save=0x65800):
    """A game as the emulator likes it: not encrypted, with its name and icon."""
    b = bytearray(0x1200 + 0x36C0)
    b[0x100:0x104] = b"NCCH"
    struct.pack_into("<Q", b, 0x118, int(tid, 16))
    struct.pack_into("<I", b, 0x180, 0x400)
    b[0x18F] = 4
    struct.pack_into("<II", b, 0x1A0, 8, 0x20)
    struct.pack_into("<Q", b, 0x3C0, save)
    struct.pack_into("<8sII", b, 0x1000, b"icon", 0, 0x36C0)
    b[0x1200:0x1204] = b"SMDH"
    for lang in range(12):
        n = name.encode("utf-16le")
        b[0x1208 + lang * 0x200 + 0x80:][:len(n)]
        b[0x1208 + lang * 0x200 + 0x80:0x1208 + lang * 0x200 + 0x80 + len(n)] = n
    return bytes(b)
