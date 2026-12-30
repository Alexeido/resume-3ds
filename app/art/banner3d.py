"""The animated 3D model shown on the top screen of the HOME menu.

    python3 banner3d.py PYCGFX_FOLDER [PREVIEW.png]

Writes banner.cgfx, which is already stored here: only run it when something changes.
Needs Python 3.12, numpy, pillow, fonttools, shapely, mapbox_earcut, gltflib and the converter
https://github.com/skyfloogle/pycgfx (MIT).

The HOME menu turns the whole model around the vertical axis, once every ten seconds, and faster
when the user blows into the microphone. So here:
  - What must stay still (the name, the platform and the consoles) is a "billboard": it always faces
    the camera. Its bone is on the axis, or it would go round in circles.
  - The arrows on the platform are painted on it, and what moves is the painting: a texture that slides
    along a ring. As parts of their own they would leave the platform: what hangs from a billboard is
    not one, and turning the other way at the menu's pace stops working when the user blows.
  - The cloud, which is on the axis, just lets itself be turned.
Learnt from https://github.com/GabeSud0/pokeplatinum-3ds/pull/149, tested there on a console."""
import io, json, math, struct, sys, tempfile
from pathlib import Path
import mapbox_earcut, numpy as np
import logo

HERE = Path(__file__).resolve().parent
LOOP = 10.0  # seconds until it repeats: what the HOME menu takes to turn the model once
TAU = math.tau

# colour, own light, roughness (lower is shinier)
MATS = {  # blue and green: the two arrows of the icon
    "white": ((.95, .97, 1), 0, .35), "blue": ((.08, .46, .86), .15, .35), "green": ((.38, .72, .16), .15, .35), "deep": ((.03, .27, .52), 0, .35),
    "rim": ((.30, .70, .98), .12, .3), "gold": ((.86, .66, .22), 0, .2), "black": ((.13, .14, .18), 0, .2),
    "screen": ((.16, .50, .78), .15, 1), "text": ((.02, .25, .52), 0, .9), "accent": ((.05, .60, .95), .1, .6), "halo": ((1, 1, 1), .6, 1),
    "arrows": ((.95, .97, 1), 0, .35),  # as "white", with the texture on top
}


# ---- Meshes: (points, normals, triangles) ----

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
    """Spins a (radius, height) profile around Z. Each segment has its own normal: sharp edges."""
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
    """Raises a flat outline (the first ring is the outside, the rest are holes) from z0 to z1."""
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


# ---- Parts. The platform and what is on it are built with the Z axis up ----

RING = (5.05, 7.75)  # radii of the strip the arrows slide along


def arrow_ring(z, n=48):  # as many sides as lathe(), or there would be gaps
    """The strip, with texture coordinates: along it (the drawing fits twice) and across it."""
    a = np.arange(n + 1) * TAU / n
    p = np.concatenate([np.stack([r * np.cos(a), r * np.sin(a), 0 * a + z], 1) for r in RING])
    uv = np.concatenate([np.stack([a / math.pi, 0 * a + v], 1) for v in (0, 1)])
    i = np.arange(n); j = i + n + 1
    return p, np.tile([0., 0, 1], (len(p), 1)), np.concatenate([np.stack([i, j, j + 1], 1), np.stack([i, j + 1, i + 1], 1)]), uv


def arrow_texture(w=256, h=16, k=8):
    """Half a turn unrolled, with one arrow. Opaque: see-through things can hang the HOME menu."""
    from PIL import Image, ImageDraw
    im = Image.new("RGB", (w * k, h * k), "white"); d = ImageDraw.Draw(im)
    pt = lambda deg, off: (deg / 180 * w * k, (.5 + off / (RING[1] - RING[0])) * h * k)
    d.polygon([pt(14, -.6), pt(126, -.6), pt(126, -1.22), pt(156, 0), pt(126, 1.22), pt(126, .6), pt(14, .6)], fill=(0, 120, 212))
    return im.resize((w, h), Image.LANCZOS)


def console(x, turn):
    """An open 3DS on the platform, facing the camera; `turn`, a little to one side."""
    body = extrude([round_rect(3.1, 1.75, .28)], 0, .26, .06)
    back = (body[0] * [1, 1, -1] + [0, 0, .26], body[1] * [1, 1, -1], body[2][:, ::-1])  # the same one, with the bevel facing down
    screen = lambda w, h: extrude([round_rect(w, h, .06, 1)], .24, .29)
    # The lid turns on the hinge, which is at y = +0.875.
    up = lambda m: move(move(m, by=(0, .875, 0)), rot("x", 62), (0, .875, .13))
    place = lambda m: move(m, rot("z", turn) * 1.12, (x, -1.1, .14))
    return place(join(body, up(body), up(back))), place(join(screen(1.5, 1.05), up(screen(2.5, 1.2))))


def cloud_sdf(p):
    """Distance from each point to the surface of a cloud 1 wide: the same balls as the one in the icon, merged."""
    q = p * [1, 1, 1.2]
    d = np.stack([np.linalg.norm(q - [x - .5, y - .3, 0], axis=1) - r for x, y, r in ((.24, .19, .19), (.50, .33, .27), (.78, .21, .21))] +
                 [np.linalg.norm(np.maximum(np.abs(q - [.01, -.17, 0]) - [.30, .02, .02], 0), axis=1) - .13])
    return -np.log(np.sum(np.exp(-d * 42), 0)) / 42


def cloud(s=9.4, detail=4):
    """Every point can be seen from its centre, so a ball is pushed in until it touches the surface."""
    sdf = cloud_sdf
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


def split(m, times):
    """Cuts each triangle into four, `times` times."""
    p, n, t = m
    for _ in range(times):
        a, b, c = p[t[:, 0]], p[t[:, 1]], p[t[:, 2]]; x, y, z = n[t[:, 0]], n[t[:, 1]], n[t[:, 2]]; k = len(t); i = np.arange(k)
        p = np.concatenate([a, b, c, (a + b) / 2, (b + c) / 2, (c + a) / 2]); n = np.concatenate([x, y, z, (x + y) / 2, (y + z) / 2, (z + x) / 2])
        t = np.concatenate([np.stack([i + q * k for q in f], 1) for f in ((0, 3, 5), (3, 1, 4), (5, 4, 2), (3, 4, 5))])
    return p, n, t


def straight_arrow(x, up, s=9.4):
    """An arrow stuck to the cloud, following its curve, at the front and at the back."""
    k, w, y0, y1 = (1 if up else -1), .043 * s, -.15 * s, .19 * s
    pts = [(-w, -1), (w, -1), (w, .1), (3 * w, .1), (0, 1), (-3 * w, .1), (-w, .1)]
    h = (y1 - y0) / 2
    p, n, t = split(extrude([[(x * s + a, (y0 + y1) / 2 + k * b * h) for a, b in pts]], 0, 1), 2)
    lo, hi = np.zeros(len(p)), np.full(len(p), .5)
    for _ in range(20):
        m = (lo + hi) / 2; inside = cloud_sdf(np.column_stack([p[:, :2] / s, m])) < 0
        lo, hi = np.where(inside, m, lo), np.where(inside, hi, m)
    q = np.column_stack([p[:, :2] / s, lo])
    c = np.stack([cloud_sdf(q + e) - cloud_sdf(q - e) for e in np.eye(3) * 1e-3], 1); c /= np.linalg.norm(c, axis=1)[:, None]
    face = n[:, 2] > .5
    front = (np.column_stack([p[:, :2], lo * s - .3 + .6 * p[:, 2]]), np.where(face[:, None], c * [.5, .5, 1], n), t)
    front[1][:] /= np.linalg.norm(front[1], axis=1)[:, None]
    return join(front, (front[0] * [1, 1, -1], front[1] * [1, 1, -1], front[2][:, ::-1]))


BORDER = .24


def title(size, depth, bevel=.045):
    """The logo from logo.py in relief, centred, and a white border around it that can be told apart on a
    dark theme; `size` is the height of the R."""
    k, out = size / 705, []
    main, extra = logo.shapes()
    for shape, d in ((main, depth), (extra, depth + .12)):
        out.append(join(*(extrude([np.array(r.coords[:-1]) * k for r in (p.exterior, *p.interiors)], 0, d, bevel) for p in logo.pieces(shape))))
    border = main.union(extra).buffer(BORDER / k, quad_segs=3).simplify(4)
    out.append(join(*(extrude([np.array(r.coords[:-1]) * k for r in (p.exterior, *p.interiors)], 0, depth * .55) for p in logo.pieces(border))))
    mid = (out[0][0][:, 0].min() + out[0][0][:, 0].max()) / 2
    return [move(m, by=(-mid, 0, 0)) for m in out]


def parts():
    a, b = console(-2.45, 14), console(2.45, -14)
    tilt = lambda m: move((m[0] * .88, m[1], m[2]), rot("x", TILT[1]), TILT[0])
    ring = arrow_ring(.1)
    out = {
        "Base": [(mat, tilt(m)) for mat, m in (
            ("deep", lathe([(0, -1.75), (6.9, -1.75), (8.3, -.35)])), ("rim", lathe([(8.3, -.35), (8.3, .02), (7.95, .22)])),
            ("white", join(lathe([(7.95, .22), (RING[1], .1)]), lathe([(RING[0], .1), (0, .1)]))), ("gold", a[0]), ("black", b[0]), ("screen", join(a[1], b[1])))] + [("arrows", (*tilt(ring[:3]), ring[3]))],
        "Cloud": [(mat, (m[0] * .88, *m[1:])) for mat, m in (("white", cloud()), ("blue", straight_arrow(-.13, True)), ("green", straight_arrow(.15, False)))],
        "Title": [(mat, move(m, rot("x", -8), (0, -6.35, 6.5))) for mat, m in zip(("text", "accent", "halo"), title(3.1, .8))],
    }
    return out


TILT = ((0, -.35, 0), -70)
CLOUD_Y = 5.15
# One bone per row: name and position.
NODES = [("Base", (0, 0, 0)), ("Cloud", (0, CLOUD_Y, 0)), ("Title", (0, 0, 0))]
FACING = ("Base", "Title")  # billboards


def pose(t):
    """The cloud's height at second t."""
    return CLOUD_Y + .3 * math.sin(TAU * t * 3 / LOOP)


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
    ps = parts()
    for name, pos in NODES:
        prims = []
        for mat, (p, n, t, *uv) in ps[name]:
            tris += len(t)
            at = {"POSITION": add(p.astype("<f4"), "VEC3", 5126, True), "NORMAL": add(n.astype("<f4"), "VEC3", 5126)}
            if uv: at["TEXCOORD_0"] = add(uv[0].astype("<f4"), "VEC2", 5126)
            prims.append({"attributes": at, "indices": add(t.astype("<u2").reshape(-1), "SCALAR", 5123), "material": mats.index(mat)})
        nodes.append({"name": name, "translation": [float(x) for x in pos], "mesh": len(meshes)}); meshes.append({"name": name, "primitives": prims})
    ts = np.linspace(0, LOOP, 97); tin = add(ts.astype("<f4"), "SCALAR", 5126, True)
    samp = [{"input": tin, "interpolation": "LINEAR", "output": add(np.array([(0, pose(t), 0) for t in ts], "<f4"), "VEC3", 5126)}]
    chans = [{"sampler": 0, "target": {"node": names.index("Cloud"), "path": "translation"}}]
    while len(blob) % 4: blob.append(0)
    png = io.BytesIO(); arrow_texture().save(png, "PNG"); png = png.getvalue()
    views.append({"buffer": 0, "byteOffset": len(blob), "byteLength": len(png)}); blob.extend(png)
    look = lambda k, c, r: {"baseColorFactor": [*c, 1], "roughnessFactor": r, **({"baseColorTexture": {"index": 0}} if k == "arrows" else {})}
    doc = {"asset": {"version": "2.0"}, "scene": 0, "scenes": [{"nodes": list(range(len(NODES)))}], "nodes": nodes, "meshes": meshes,
           "materials": [{"name": k, "pbrMetallicRoughness": look(k, c, r)} for k, (c, _, r) in MATS.items()],
           "images": [{"name": "arrows", "mimeType": "image/png", "bufferView": len(views) - 1}], "textures": [{"source": 0}],
           "animations": [{"name": "idle", "samplers": samp, "channels": chans}], "bufferViews": views, "accessors": acc, "buffers": [{"byteLength": len(blob)}]}
    while len(blob) % 4: blob.append(0)
    js = json.dumps(doc).encode(); js += b" " * (-len(js) % 4)
    path.write_bytes(struct.pack("<4sII", b"glTF", 2, 28 + len(js) + len(blob)) + struct.pack("<I4s", len(js), b"JSON") + js + struct.pack("<I4s", len(blob), b"BIN\0") + blob)
    return tris


LIGHT = np.array([.35, -.55, -.76]) / np.linalg.norm([.35, -.55, -.76])  # where the light goes
AMBIENT = .42


def convert(tool, src):
    sys.path.insert(0, str(tool)); sys.dont_write_bytecode = True
    import gltflib, main as pycgfx
    from cgfx.shared import ColorFloat, Vector3
    from cgfx.canm import CANM, CANMBoneVector2, FloatAnimationCurve, FloatSegment, InterpolationType, QuantizationType, RepeatMethod, StepLinear64Key
    from cgfx.sobj import BillboardMode
    c = pycgfx.convert_gltf(gltflib.GLTF.load(str(src), load_file_resources=True))
    model = c.data.models["COMMON"]
    bones = model.skeleton.bones
    for mesh in model.meshes.data.contents:  # each mesh says which bone it is on: some banners hang the menu otherwise
        mesh.mesh_node_name = bones[next(n[0] for n in NODES if mesh.name.startswith(n[0] + "_"))]
    for name in FACING: bones[name].billboard_mode = BillboardMode.Screen
    anim = c.data.skeletal_animations["COMMON"]
    assert anim.frame_size == LOOP * 60
    for name in anim.member_animations_data:
        bone = anim.member_animations_data[name]
        for curve in vars(bone).values():
            if isinstance(curve, FloatAnimationCurve):
                curve.start_frame, curve.end_frame = 0.0, LOOP * 60
                curve.pre_repeat_method = curve.post_repeat_method = RepeatMethod.Repeat
    # The arrows' texture slides two drawings, a full turn, per loop.
    curve, seg = FloatAnimationCurve(), FloatSegment()
    curve.start_frame, curve.end_frame = seg.start_frame, seg.end_frame = 0.0, LOOP * 60
    curve.pre_repeat_method = curve.post_repeat_method = RepeatMethod.Repeat
    seg.interpolation, seg.quantization = InterpolationType.Linear, QuantizationType.StepLinear64
    seg.keys = [StepLinear64Key(0.0, 0.0), StepLinear64Key(LOOP * 60, 2.0)]
    curve.segments.append(seg)
    slide, mover = CANM(), CANMBoneVector2()
    slide.name, slide.target_animation_group_name, slide.frame_size = "COMMON", "MaterialAnimation", LOOP * 60
    mover.bone_path, mover.x = 'Materials["arrows"].TextureCoordinators[0].Translate', curve
    slide.member_animations_data.add(mover.bone_path, mover)
    c.data.material_animations.add(slide.name, slide)
    for name in model.materials:
        col, glow, _ = MATS[name]
        m = model.materials[name].material_color
        m.ambient = ColorFloat(*(x * AMBIENT for x in col), 1)
        m.emission = ColorFloat(*(x * glow for x in col), 0)
    c.data.lights["TheLight"].position_or_direction = Vector3(*map(float, LIGHT))
    return pycgfx.write(c)


def preview(out, times=(0, 1.2, 2.5, 4.2, 6, 8.4), k=2):
    """The same thing the console will do, computed here: HOME menu camera, its turning and model light. On a light theme and on a dark one."""
    from PIL import Image
    tex = np.asarray(arrow_texture(), float) / 255
    ps, sheet = parts(), Image.new("RGB", (400 * 3, 172 * 2))
    for f, t in enumerate(times):
        W, H = 400 * k, 240 * k
        img = np.linspace(*(([.93, .94, .96], [.80, .83, .88]) if f < 3 else ([.13, .14, .17], [.05, .05, .07])), H)[:, None, :].repeat(W, 1); zb = np.full((H, W), -1e9)
        for name, pos in NODES:
            r = np.eye(3) if name in FACING else rot("y", -360 * t / LOOP)
            if name == "Cloud": pos = (0, pose(t), 0)
            for mat, (*m, uv) in ((a, b if len(b) == 4 else (*b, None)) for a, b in ps[name]):
                p, n, tri = move(m, r, pos); col, glow, rough = MATS[mat]; col = np.array(col)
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
                    px = w0[..., None] * c[i0] + w1[..., None] * c[i1] + w2[..., None] * c[i2]
                    if uv is not None:
                        q = w0[..., None] * uv[i0] + w1[..., None] * uv[i1] + w2[..., None] * uv[i2]
                        px = px * tex[(q[..., 1] * 16).astype(int) % 16, ((q[..., 0] - 2 * t / LOOP) * 256).astype(int) % 256]
                    img[ya:yb, xa:xb][ok] = px[ok]
        im = Image.fromarray((img * 255).astype("uint8")).resize((400, 240), Image.LANCZOS)
        sheet.paste(im.crop((0, 40, 400, 212)), (f % 3 * 400, f // 3 * 172))  # what the HOME menu's bars leave in view
    sheet.save(out)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        n = glb(Path(tmp) / "banner.glb")
        data = convert(sys.argv[1], Path(tmp) / "banner.glb")
    (HERE / "banner.cgfx").write_bytes(data)
    print(f"banner.cgfx: {len(data)} bytes, {n} triangles")
    if len(sys.argv) > 2: preview(sys.argv[2])
