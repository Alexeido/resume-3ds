"""El modelo 3D animado que se ve en la pantalla de arriba del menu HOME.

    python3 banner3d.py CARPETA_DE_PYCGFX [VISTA_PREVIA.png]

Escribe banner.cgfx, que ya esta guardado aqui: solo hay que ejecutarlo si se cambia algo.
Necesita Python 3.12, numpy, pillow, fonttools, shapely, mapbox_earcut, gltflib y el conversor
https://github.com/skyfloogle/pycgfx (MIT)."""
import json, math, struct, sys, tempfile
from pathlib import Path
import mapbox_earcut, numpy as np
import logo

HERE = Path(__file__).resolve().parent
LOOP = 8.0  # segundos que tarda en repetirse
TAU = math.tau

# color, luz propia, aspereza (menos es mas brillante)
MATS = {
    "white": ((.95, .97, 1), 0, .35), "blue": ((.04, .46, .80), 0, .3), "deep": ((.03, .27, .52), 0, .35),
    "rim": ((.30, .70, .98), .12, .3), "gold": ((.86, .66, .22), 0, .2), "black": ((.13, .14, .18), 0, .2),
    "screen": ((.55, .85, 1), .45, .3), "text": ((.02, .25, .52), 0, .9), "accent": ((.05, .60, .95), .1, .6),
}


# ---- Mallas: (puntos, normales, triangulos) ----

def join(*ms):
    p, n, t, k = [], [], [], 0
    for a, b, c in ms:
        p.append(a); n.append(b); t.append(c + k); k += len(a)
    return np.concatenate(p), np.concatenate(n), np.concatenate(t)


def move(m, mat=np.eye(3), by=(0, 0, 0)):
    return m[0] @ mat.T + np.array(by), m[1] @ mat.T, m[2]


def rot(axis, deg):
    c, s = math.cos(math.radians(deg)), math.sin(math.radians(deg))
    return np.array({"x": [[1, 0, 0], [0, c, -s], [0, s, c]], "y": [[c, 0, s], [0, 1, 0], [-s, 0, c]], "z": [[c, -s, 0], [s, c, 0], [0, 0, 1]]}[axis])


def lathe(profile, n=48):
    """Gira un perfil (radio, altura) alrededor de Z. Cada tramo lleva su normal: aristas vivas."""
    a = np.arange(n + 1) * TAU / n
    ring = np.stack([np.cos(a), np.sin(a), 0 * a], 1)
    out = []
    for (r0, z0), (r1, z1) in zip(profile, profile[1:]):
        nr, nz = z1 - z0, r0 - r1
        k = math.hypot(nr, nz)
        nv = ring * nr / k + [0, 0, nz / k]
        p = np.concatenate([ring * r0 + [0, 0, z0], ring * r1 + [0, 0, z1]])
        i = np.arange(n); j = i + n + 1
        t = np.concatenate([np.stack([i, i + 1, j + 1], 1), np.stack([i, j + 1, j], 1)])
        keep = [len({tuple(np.round(p[v], 6)) for v in f}) == 3 for f in t]
        out.append((p, np.concatenate([nv, nv]), t[keep]))
    return join(*out)


def extrude(rings, z0, z1, bevel=0.0):
    """Levanta un contorno plano (el primero por fuera, los demas agujeros) de z0 a z1."""
    fixed = []
    for i, r in enumerate(rings):
        r = np.asarray(r, float)
        area = np.sum(r[:, 0] * np.roll(r[:, 1], -1) - np.roll(r[:, 0], -1) * r[:, 1])
        fixed.append(r if (area > 0) == (i == 0) else r[::-1])
    out, top = [], []
    for r in fixed:
        e = np.roll(r, -1, 0) - r
        nn = np.stack([e[:, 1], -e[:, 0]], 1) / np.linalg.norm(e, axis=1)[:, None]
        m = nn + np.roll(nn, 1, 0)
        m /= np.maximum(np.sum(m * m, 1) / 2, .5)[:, None]
        inner = r - m * bevel
        top.append(inner)
        for a, b, za, zb, up in ((r, r, z0, z1 - bevel, 0), (r, inner, z1 - bevel, z1, 1)):
            if za == zb: continue
            n = len(r); i = np.arange(n); k = (i + 1) % n
            z = lambda q, h: np.column_stack([q, np.full(n, h)])
            p = np.concatenate([z(a, za), z(a[k], za), z(b[k], zb), z(b, zb)])
            v = np.column_stack([nn, np.full(n, float(up))]); v /= np.linalg.norm(v, axis=1)[:, None]
            out.append((p, np.tile(v, (4, 1)), np.concatenate([np.stack([i, i + n, i + 2 * n], 1), np.stack([i, i + 2 * n, i + 3 * n], 1)])))
    flat = np.concatenate(top)
    t = mapbox_earcut.triangulate_float64(flat, np.cumsum([len(r) for r in top]).astype(np.uint32)).reshape(-1, 3).astype(int)
    d = flat[t]; u, w = d[:, 1] - d[:, 0], d[:, 2] - d[:, 0]; c = u[:, 0] * w[:, 1] - u[:, 1] * w[:, 0]; t[c < 0] = t[c < 0][:, ::-1]
    out.append((np.column_stack([flat, np.full(len(flat), z1)]), np.tile([0., 0, 1], (len(flat), 1)), t))
    return join(*out)


def round_rect(w, h, r, n=4):
    c = [(w / 2 - r, h / 2 - r, 0), (r - w / 2, h / 2 - r, 90), (r - w / 2, r - h / 2, 180), (w / 2 - r, r - h / 2, 270)]
    return [(x + r * math.cos(math.radians(a + 90 * i / n)), y + r * math.sin(math.radians(a + 90 * i / n))) for x, y, a in c for i in range(n + 1)]


# ---- Piezas. Lo que gira se hace con el eje Z hacia arriba: ver NODES ----

def curved_arrow(a0, a1, r0, r1, head):
    a = np.radians(np.linspace(a0, a1, 19)); h = math.radians(a1 + head); m = (r0 + r1) / 2; w = (r1 - r0) * 1.05
    pt = lambda r, t: (r * math.cos(t), r * math.sin(t))
    return [[pt(r1, t) for t in a] + [pt(m + w, a[-1]), pt(m, h), pt(m - w, a[-1])] + [pt(r0, t) for t in a[::-1]]]


def console(at, side):
    """Una 3DS abierta que mira hacia fuera de la plataforma."""
    body = extrude([round_rect(3.1, 1.75, .28)], 0, .26, .06)
    back = (body[0] * [1, 1, -1] + [0, 0, .26], body[1] * [1, 1, -1], body[2][:, ::-1])  # la misma, con el bisel hacia abajo
    screen = lambda w, h: extrude([round_rect(w, h, .06, 1)], .24, .29)
    # La tapa gira sobre la bisagra, que esta en y = +0.875.
    up = lambda m: move(move(m, by=(0, .875, 0)), rot("x", 62), (0, .875, .13))
    place = lambda m: move(m, rot("z", at + 90) * 1.12, (side * math.cos(math.radians(at)), side * math.sin(math.radians(at)), .14))
    return place(join(body, up(body), up(back))), place(join(screen(1.5, 1.05), up(screen(2.5, 1.2))))


def cloud(s=9.4, detail=4):
    """Las mismas bolas que la nube del icono, fundidas. Es convexa vista desde el centro."""
    balls = [(.24, .19, .19), (.50, .33, .27), (.78, .21, .21)]
    def sdf(p):
        q = p * [1, 1, 1.3]
        d = np.stack([np.linalg.norm(q - [x - .5, y - .3, 0], axis=1) - r for x, y, r in balls] +
                     [np.linalg.norm(np.maximum(np.abs(q - [.01, -.17, 0]) - [.30, .02, .02], 0), axis=1) - .13])
        return -np.log(np.sum(np.exp(-d * 42), 0)) / 42
    g = (1 + 5 ** .5) / 2
    v = np.array([(-1, g, 0), (1, g, 0), (-1, -g, 0), (1, -g, 0), (0, -1, g), (0, 1, g), (0, -1, -g), (0, 1, -g), (g, 0, -1), (g, 0, 1), (-g, 0, -1), (-g, 0, 1)])
    f = [(0, 11, 5), (0, 5, 1), (0, 1, 7), (0, 7, 10), (0, 10, 11), (1, 5, 9), (5, 11, 4), (11, 10, 2), (10, 7, 6), (7, 1, 8),
         (3, 9, 4), (3, 4, 2), (3, 2, 6), (3, 6, 8), (3, 8, 9), (4, 9, 5), (2, 4, 11), (6, 2, 10), (8, 6, 7), (9, 8, 1)]
    v = [tuple(x / np.linalg.norm(x)) for x in v]
    for _ in range(detail - 1):
        mid, nf = {}, []
        def half(a, b):
            k = (min(a, b), max(a, b))
            if k not in mid:
                m = np.add(v[a], v[b]); v.append(tuple(m / np.linalg.norm(m))); mid[k] = len(v) - 1
            return mid[k]
        for a, b, c in f:
            x, y, z = half(a, b), half(b, c), half(c, a)
            nf += [(a, x, z), (b, y, x), (c, z, y), (x, y, z)]
        f = nf
    d = np.array(v); lo, hi = np.zeros(len(d)), np.full(len(d), .9)
    for _ in range(26):
        m = (lo + hi) / 2; inside = sdf(d * m[:, None]) < 0
        lo, hi = np.where(inside, m, lo), np.where(inside, hi, m)
    p = d * lo[:, None]
    n = np.stack([sdf(p + e) - sdf(p - e) for e in np.eye(3) * 1e-3], 1); n /= np.linalg.norm(n, axis=1)[:, None]
    return p * s, n, np.array(f)


def straight_arrow(x, up, s=9.4):
    k, w, y0, y1 = (1 if up else -1), .043 * s, -.15 * s, .20 * s
    pts = [(-w, -1), (w, -1), (w, .1), (3 * w, .1), (0, 1), (-3 * w, .1), (-w, .1)]
    h = (y1 - y0) / 2
    ring = [[(x * s + a, (y0 + y1) / 2 + k * b * h) for a, b in pts]]
    front = extrude(ring, 0, .235 * s, .05)
    return join(front, (front[0] * [1, 1, -1], front[1] * [1, 1, -1], front[2][:, ::-1]))  # y por detras


def title(size, depth, bevel=.045):
    """El logotipo de logo.py en relieve, centrado; `size` es el alto de la R."""
    k, out = size / 705, []
    main, extra = logo.shapes()
    for shape, d in ((main, depth), (extra, depth + .12)):
        out.append(join(*(extrude([np.array(r.coords[:-1]) * k for r in (p.exterior, *p.interiors)], 0, d, bevel) for p in logo.pieces(shape))))
    mid = (out[0][0][:, 0].min() + out[0][0][:, 0].max()) / 2
    return [move(m, by=(-mid, 0, 0)) for m in out]


def parts():
    up = np.array([[1., 0, 0], [0, 0, -1], [0, 1, 0]])  # de "Y arriba" a "Z arriba"
    a, b = console(0, 3.75), console(180, 3.75)
    arrows = join(*(extrude(curved_arrow(k + 14, k + 128, 5.75, 7.05, 26), .1, .62, .1) for k in (0, 180)))
    out = {
        "Base": [("deep", lathe([(0, -1.75), (6.9, -1.75), (8.3, -.35)])), ("rim", lathe([(8.3, -.35), (8.3, .02), (7.95, .22)])),
                 ("white", lathe([(7.95, .22), (7.75, .1), (0, .1)]))],
        "Turn": [("blue", arrows), ("gold", a[0]), ("black", b[0]), ("screen", join(a[1], b[1]))],
        "CloudSpin": [("white", move(cloud(), up)), ("blue", move(straight_arrow(-.13, True), up)), ("deep", move(straight_arrow(.15, False), up))],
        "Title": list(zip(("text", "accent"), title(3.1, .8))),
    }
    return {k: v if k == "Title" else [(mat, (m[0] * .88, m[1], m[2])) for mat, m in v] for k, v in out.items()}


# Un hueso por fila: nombre, padre, posicion, giro (eje, grados). El conversor solo sabe dar
# vueltas enteras sobre Z, asi que lo que gira cuelga de otro que pone Z hacia arriba.
NODES = [("Tilt", None, (0, -.6, 0), ("x", -70)), ("Base", "Tilt", (0, 0, 0), None), ("Turn", "Tilt", (0, 0, 0), None),
         ("CloudMove", None, (0, 4.7, .5), None), ("CloudUp", "CloudMove", (0, 0, 0), ("x", -90)), ("CloudSpin", "CloudUp", (0, 0, 0), None),
         ("Title", None, (0, -7.0, 6.5), ("x", -8))]


def pose(t):
    """Lo que se mueve en el segundo t: giro de la plataforma y de la nube (grados), y altura."""
    k = min(1, max(0, (t - 5.0) / 2.4)); ease = k * k * k * (k * (6 * k - 15) + 10)
    return 360 * t / LOOP, 14 * math.sin(TAU * t * 2 / LOOP) + 360 * ease, 4.7 + .4 * math.sin(TAU * t * 2 / LOOP + 1)


def glb(path):
    blob, views, acc = bytearray(), [], []
    def add(a, kind, comp, minmax=False):
        a = np.ascontiguousarray(a)
        while len(blob) % 4: blob.append(0)
        views.append({"buffer": 0, "byteOffset": len(blob), "byteLength": a.nbytes}); blob.extend(a.tobytes())
        acc.append({"bufferView": len(views) - 1, "byteOffset": 0, "componentType": comp, "count": len(a), "type": kind,
                    **({"min": np.atleast_1d(a.min(0)).tolist(), "max": np.atleast_1d(a.max(0)).tolist()} if minmax else {})})
        return len(acc) - 1
    names = [n[0] for n in NODES]; mats = list(MATS); meshes, nodes, tris = [], [], 0
    quat = lambda axis, d: [math.sin(math.radians(d) / 2) * (axis == k) for k in "xyz"] + [math.cos(math.radians(d) / 2)]
    ps = parts()
    for name, parent, pos, turn in NODES:
        nd = {"name": name, "translation": [float(x) for x in pos]}
        if turn: nd["rotation"] = quat(*turn)
        kids = [i for i, n in enumerate(NODES) if n[1] == name]
        if kids: nd["children"] = kids
        if name in ps:
            prims = []
            for mat, (p, n, t) in ps[name]:
                tris += len(t)
                prims.append({"attributes": {"POSITION": add(p.astype("<f4"), "VEC3", 5126, True), "NORMAL": add(n.astype("<f4"), "VEC3", 5126)},
                              "indices": add(t.astype("<u2").reshape(-1), "SCALAR", 5123), "material": mats.index(mat)})
            nd["mesh"] = len(meshes); meshes.append({"name": name, "primitives": prims})
        nodes.append(nd)
    ts = np.linspace(0, LOOP, 97); ps_ = [pose(t) for t in ts]; tin = add(ts.astype("<f4"), "SCALAR", 5126, True)
    samp = [{"input": tin, "interpolation": "LINEAR", "output": add(np.array([quat("z", v[i]) for v in ps_], "<f4"), "VEC4", 5126)} for i in (0, 1)]
    samp.append({"input": tin, "interpolation": "LINEAR", "output": add(np.array([(0, v[2], .5) for v in ps_], "<f4"), "VEC3", 5126)})
    chans = [{"sampler": i, "target": {"node": names.index(n), "path": p}} for i, (n, p) in
             enumerate((("Turn", "rotation"), ("CloudSpin", "rotation"), ("CloudMove", "translation")))]
    doc = {"asset": {"version": "2.0"}, "scene": 0, "scenes": [{"nodes": [i for i, n in enumerate(NODES) if n[1] is None]}], "nodes": nodes, "meshes": meshes,
           "materials": [{"name": k, "pbrMetallicRoughness": {"baseColorFactor": [*c, 1], "roughnessFactor": r}} for k, (c, _, r) in MATS.items()],
           "animations": [{"name": "idle", "samplers": samp, "channels": chans}], "bufferViews": views, "accessors": acc, "buffers": [{"byteLength": len(blob)}]}
    while len(blob) % 4: blob.append(0)
    js = json.dumps(doc).encode(); js += b" " * (-len(js) % 4)
    path.write_bytes(struct.pack("<4sII", b"glTF", 2, 28 + len(js) + len(blob)) + struct.pack("<I4s", len(js), b"JSON") + js + struct.pack("<I4s", len(blob), b"BIN\0") + blob)
    return tris


LIGHT = np.array([.35, -.55, -.76]) / np.linalg.norm([.35, -.55, -.76])  # hacia donde va la luz
AMBIENT = .42


def convert(tool, src):
    sys.path.insert(0, str(tool)); sys.dont_write_bytecode = True
    import gltflib, main as pycgfx
    from cgfx.shared import ColorFloat, Vector3
    c = pycgfx.convert_gltf(gltflib.GLTF.load(str(src), load_file_resources=True))
    model = c.data.models["COMMON"]
    for name in model.materials:
        col, glow, _ = MATS[name]
        m = model.materials[name].material_color
        m.ambient = ColorFloat(*(x * AMBIENT for x in col), 1)
        m.emission = ColorFloat(*(x * glow for x in col), 0)
    c.data.lights["TheLight"].position_or_direction = Vector3(*map(float, LIGHT))
    return pycgfx.write(c)


def preview(out, times=(0, 1.3, 2.6, 5.7, 6.2, 7), k=2):
    """Lo mismo que hara la consola, calculado aqui: camara del menu HOME y luz del modelo."""
    from PIL import Image
    ps, sheet = parts(), Image.new("RGB", (400 * 3, 240 * 2))
    for f, t in enumerate(times):
        a, b, h = pose(t); W, H = 400 * k, 240 * k
        img = np.linspace([.93, .94, .96], [.80, .83, .88], H)[:, None, :].repeat(W, 1); zb = np.full((H, W), -1e9)
        world = {}
        for name, parent, pos, turn in NODES:
            r = rot(*turn) if turn else np.eye(3); pos = np.array(pos, float)
            if name == "Turn": r = rot("z", a)
            if name == "CloudSpin": r = rot("z", b)
            if name == "CloudMove": pos[1] = h
            pr, pp = world.get(parent, (np.eye(3), np.zeros(3))); world[name] = (pr @ r, pr @ pos + pp)
            for mat, m in ps.get(name, []):
                p, n, tri = move(m, *world[name]); col, glow, rough = MATS[mat]; col = np.array(col)
                z = 44.786 - p[:, 2]; fl = H / 2 / math.tan(.523599 / 2)
                sx, sy = W / 2 + p[:, 0] * fl / z, H / 2 - (p[:, 1] - 1) * fl / z
                view = np.array([0, 1, 44.786]) - p; view /= np.linalg.norm(view, axis=1)[:, None]; hv = view - LIGHT; hv /= np.linalg.norm(hv, axis=1)[:, None]
                sh = 4 * 200 / (1 + rough * 100)
                c = col * (glow + AMBIENT + np.clip(-(n @ LIGHT), 0, 1)[:, None]) + (1 - .9 * rough) * np.clip(np.sum(n * hv, 1), 0, 1)[:, None] ** sh * (n @ -LIGHT > 0)[:, None]
                c = np.minimum(c, 1)
                for i0, i1, i2 in tri:
                    x0, y0, x1, y1, x2, y2 = sx[i0], sy[i0], sx[i1], sy[i1], sx[i2], sy[i2]
                    area = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0)
                    if area >= 0: continue
                    xa, xb, ya, yb = max(0, int(min(x0, x1, x2))), min(W, int(max(x0, x1, x2)) + 2), max(0, int(min(y0, y1, y2))), min(H, int(max(y0, y1, y2)) + 2)
                    if xa >= xb or ya >= yb: continue
                    X, Y = np.meshgrid(np.arange(xa, xb) + .5, np.arange(ya, yb) + .5)
                    w1 = ((X - x0) * (y2 - y0) - (x2 - x0) * (Y - y0)) / area; w2 = ((x1 - x0) * (Y - y0) - (X - x0) * (y1 - y0)) / area; w0 = 1 - w1 - w2
                    zz = -(w0 * z[i0] + w1 * z[i1] + w2 * z[i2]); s = zb[ya:yb, xa:xb]
                    ok = (w0 >= 0) & (w1 >= 0) & (w2 >= 0) & (zz > s); s[ok] = zz[ok]
                    img[ya:yb, xa:xb][ok] = (w0[..., None] * c[i0] + w1[..., None] * c[i1] + w2[..., None] * c[i2])[ok]
        im = Image.fromarray((img * 255).astype("uint8")).resize((400, 240), Image.LANCZOS)
        sheet.paste(im, (f % 3 * 400, f // 3 * 240))
    sheet.save(out)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        n = glb(Path(tmp) / "banner.glb")
        data = convert(sys.argv[1], Path(tmp) / "banner.glb")
    (HERE / "banner.cgfx").write_bytes(data)
    print(f"banner.cgfx: {len(data)} bytes, {n} triangulos")
    if len(sys.argv) > 2: preview(sys.argv[2])
