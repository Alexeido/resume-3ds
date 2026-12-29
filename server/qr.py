"""QR codes without dependencies: text up to 213 bytes, error correction level M."""

# version: (correction per block, [(blocks, data per block)...], alignment centres)
VERSIONS = {
    1: (10, [(1, 16)], []), 2: (16, [(1, 28)], [6, 18]), 3: (26, [(1, 44)], [6, 22]), 4: (18, [(2, 32)], [6, 26]),
    5: (24, [(2, 43)], [6, 30]), 6: (16, [(4, 27)], [6, 34]), 7: (18, [(4, 31)], [6, 22, 38]),
    8: (22, [(2, 38), (2, 39)], [6, 24, 42]), 9: (22, [(3, 36), (2, 37)], [6, 26, 46]), 10: (26, [(4, 43), (1, 44)], [6, 28, 50]),
}
MASKS = [lambda x, y: (x + y) % 2, lambda x, y: y % 2, lambda x, y: x % 3, lambda x, y: (x + y) % 3,
         lambda x, y: (x // 3 + y // 2) % 2, lambda x, y: x * y % 2 + x * y % 3,
         lambda x, y: (x * y % 2 + x * y % 3) % 2, lambda x, y: ((x + y) % 2 + x * y % 3) % 2]
EXP, LOG = [1] * 512, [0] * 256
for _i in range(1, 512):
    EXP[_i] = EXP[_i - 1] << 1 ^ (0x11D if EXP[_i - 1] > 127 else 0)
for _i in range(255):
    LOG[EXP[_i]] = _i


def _mul(a, b):
    return EXP[LOG[a] + LOG[b]] if a and b else 0


def _ecc(data, n):
    gen = [1]
    for i in range(n):
        gen = [a ^ _mul(b, EXP[i]) for a, b in zip(gen + [0], [0] + gen)]
    rem = list(data) + [0] * n
    for i in range(len(data)):
        k = rem[i]
        for j, g in enumerate(gen):
            rem[i + j] ^= _mul(g, k)
    return rem[-n:]


def _bch(value, poly, bits):
    r = value << bits
    while r.bit_length() > bits:
        r ^= poly << (r.bit_length() - bits - 1)
    return value << bits | r


def _codewords(data, version):
    ecc, groups, _ = VERSIONS[version]
    size = sum(n * k for n, k in groups)
    bits = "0100" + format(len(data), "08b" if version < 10 else "016b") + "".join(format(b, "08b") for b in data)
    bits += "0" * min(4, size * 8 - len(bits))
    bits += "0" * (-len(bits) % 8)
    out = [int(bits[i:i + 8], 2) for i in range(0, len(bits), 8)]
    out += [(0xEC, 0x11)[i % 2] for i in range(size - len(out))]
    blocks, pos = [], 0
    for n, k in groups:
        for _ in range(n):
            blocks.append(out[pos:pos + k])
            pos += k
    codes = [_ecc(b, ecc) for b in blocks]
    mix = [b[i] for i in range(max(map(len, blocks))) for b in blocks if i < len(b)]
    return mix + [c[i] for i in range(ecc) for c in codes]


def _penalty(m):
    n, score = len(m), 0
    for rows in (m, list(zip(*m))):
        for row in rows:
            line = "".join("1" if c else "0" for c in row)
            for ch in "01":
                score += sum(len(r) - 2 for r in line.replace("10"[int(ch)], " ").split() if len(r) >= 5)
            score += 40 * sum(line[i:i + 11] in ("10111010000", "00001011101") for i in range(n - 10))
    score += 3 * sum(m[y][x] == m[y][x + 1] == m[y + 1][x] == m[y + 1][x + 1] for y in range(n - 1) for x in range(n - 1))
    dark = sum(map(sum, m)) * 100 / n / n
    return score + 10 * int(abs(dark - 50) / 5)


def matrix(text):
    """Rows of 0 and 1 (1: black), without the white margin."""
    data = text.encode()
    fits = [v for v, (_, g, _) in VERSIONS.items() if sum(n * k for n, k in g) >= len(data) + (2 if v < 10 else 3)]
    if not fits:
        raise ValueError("demasiado largo para un QR")
    version = fits[0]
    n = 17 + 4 * version
    grid = [[None] * n for _ in range(n)]

    def put(x, y, v):
        if 0 <= x < n and 0 <= y < n:
            grid[y][x] = int(v)

    for cx, cy in ((3, 3), (n - 4, 3), (3, n - 4)):
        for dy in range(-4, 5):
            for dx in range(-4, 5):
                put(cx + dx, cy + dy, max(abs(dx), abs(dy)) not in (2, 4))
    centers = VERSIONS[version][2]
    for cy in centers:
        for cx in centers:
            if grid[cy][cx] is None:
                for dy in range(-2, 3):
                    for dx in range(-2, 3):
                        put(cx + dx, cy + dy, max(abs(dx), abs(dy)) != 1)
    for i in range(8, n - 8):
        grid[6][i] = grid[i][6] = int(i % 2 == 0)

    def marks(mask):  # which mask and which version they are
        f = _bch(mask, 0x537, 10) ^ 0x5412  # level M is 00
        for i in range(15):
            bit = f >> i & 1
            put(8, i if i < 6 else i + 1 if i < 8 else n - 15 + i, bit)
            put(n - 1 - i if i < 8 else 7 if i == 8 else 14 - i, 8, bit)
        put(8, n - 8, 1)
        if version >= 7:
            v = _bch(version, 0x1F25, 12)
            for i in range(18):
                put(n - 11 + i % 3, i // 3, v >> i & 1)
                put(i // 3, n - 11 + i % 3, v >> i & 1)

    marks(0)
    free = []
    for i, right in enumerate([x for x in range(n - 1, 0, -2) if x > 6] + [5, 3, 1]):
        for y in range(n - 1, -1, -1) if i % 2 == 0 else range(n):
            free += [(x, y) for x in (right, right - 1) if grid[y][x] is None]
    bits = [w >> k & 1 for w in _codewords(data, version) for k in range(7, -1, -1)]
    bits += [0] * (len(free) - len(bits))
    best = None
    for mask, flip in enumerate(MASKS):
        for (x, y), b in zip(free, bits):
            grid[y][x] = b ^ (flip(x, y) == 0)
        marks(mask)
        score = _penalty(grid)
        if best is None or score < best[0]:
            best = score, [row[:] for row in grid]
    return best[1]


def svg(text):
    m = matrix(text)
    n = len(m) + 8  # 4 modules of margin on each side, as the standard requires
    d = "".join(f"M{x + 4} {y + 4}h1v1h-1z" for y, row in enumerate(m) for x, c in enumerate(row) if c)
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {n} {n}" shape-rendering="crispEdges" role="img" '
            f'aria-label="Código QR"><rect width="{n}" height="{n}" fill="#fff"/><path d="{d}" fill="#000"/></svg>')


def terminal(text):
    m = matrix(text)
    w = len(m) + 4
    rows = [[0] * w] * 2 + [[0, 0, *r, 0, 0] for r in m] + [[0] * w] * 3
    return "\n".join("\x1b[30;47m" + "".join(" ▄▀█"[a * 2 + b] for a, b in zip(rows[i], rows[i + 1])) + "\x1b[0m"
                     for i in range(0, len(rows) - 1, 2))
