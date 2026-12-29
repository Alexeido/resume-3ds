"""The Resume logo: a "play" in the R and a pause in the u.

    python3 logo.py      writes logo.svg, ui/logo.png and server/logo.svg

They are already stored: only run it when something changes. Needs pillow, fonttools and
shapely. The letters are Nunito Black (OFL), with the R and the u redrawn."""
import math
from pathlib import Path
from fontTools.pens.recordingPen import DecomposingRecordingPen
from fontTools.ttLib import TTFont
from shapely import affinity
from shapely.geometry import Point, Polygon, box
from shapely.ops import unary_union

HERE = Path(__file__).resolve().parent
SLANT, TRACK, X_HEIGHT = 9, -22, 504
BLUE, SKY = "#08488c", "#00a0eb"


def glyph(font, ch):
    gs = font.getGlyphSet(); g = gs[font.getBestCmap()[ord(ch)]]; pen = DecomposingRecordingPen(gs); g.draw(pen)
    rings, cur = [], []
    for op, a in pen.value:
        if op == "moveTo": cur = [a[0]]
        elif op == "lineTo": cur.append(a[0])
        elif op == "qCurveTo":
            p0 = cur[-1]
            for i, c in enumerate(a[:-1]):
                e = a[-1] if i == len(a) - 2 else ((c[0] + a[i + 1][0]) / 2, (c[1] + a[i + 1][1]) / 2)
                cur += [tuple((1 - t) ** 2 * p0[k] + 2 * t * (1 - t) * c[k] + t * t * e[k] for k in (0, 1)) for t in (.25, .5, .75, 1)]
                p0 = e
        elif op == "closePath": rings.append(cur)
    area = lambda r: sum(r[i - 1][0] * r[i][1] - r[i][0] * r[i - 1][1] for i in range(len(r)))
    sign = area(max(rings, key=lambda r: abs(area(r))))
    shape = unary_union([Polygon(r).buffer(0) for r in rings if area(r) * sign > 0])
    for r in rings:
        if area(r) * sign < 0: shape = shape.difference(Polygon(r).buffer(0))
    return shape, g.width


def rounded(shape, r):
    return shape.buffer(-r).buffer(r)


def letter_r(font):
    r, width = glyph(font, "R")
    h, cx, cy = 285, 318, 478
    play = rounded(Polygon([(cx - h * .324, cy - h / 2), (cx + h * .576, cy), (cx - h * .324, cy + h / 2)]), 24)
    return Polygon(r.exterior).difference(play), play, width


def letter_u():
    w, mid, low, cut, gap = 172, 128, -12, 150, 32  # stem, gap, bottom, where it is split and by how much
    x0, x1 = 42, 42 + 2 * w + mid; cx, ro = (x0 + x1) / 2, (x1 - x0) / 2
    cup = unary_union([box(x0, low + ro, x1, X_HEIGHT), Point(cx, low + ro).buffer(ro, quad_segs=24)]).intersection(box(0, -99, 999, cut))
    bars = unary_union([rounded(box(x, cut + gap, x + w, X_HEIGHT), 46) for x in (x0, x1 - w)])
    return rounded(cup, 16), bars, x1 + 42


def shapes():
    """(letters, accents): two shapely shapes, with the baseline at y = 0 and starting at x = 0."""
    font = TTFont(HERE / "Nunito-Black.ttf"); x, main, extra = 0, [], []
    for ch in "Resume":
        g, a, w = letter_r(font) if ch == "R" else letter_u() if ch == "u" else (lambda s: (s[0], None, s[1]))(glyph(font, ch))
        main.append(affinity.translate(g, x)); extra += [affinity.translate(a, x)] if a else []
        x += w + TRACK
    out = [affinity.skew(unary_union(s), xs=SLANT, origin=(0, 0)).simplify(1.2) for s in (main, extra)]
    left = min(s.bounds[0] for s in out)
    return [affinity.translate(s, -left) for s in out]


def pieces(shape):
    return list(shape.geoms) if hasattr(shape, "geoms") else [shape]


def svg(main, extra, a, b, attrs=""):
    x1, y1 = max(s.bounds[2] for s in (main, extra)), max(s.bounds[3] for s in (main, extra)); y0 = min(s.bounds[1] for s in (main, extra))
    path = lambda s: "".join("M" + "L".join(f"{x:.0f} {y1 - y:.0f}" for x, y in r.coords[:-1]) + "Z" for p in pieces(s) for r in (p.exterior, *p.interiors))
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {math.ceil(x1)} {math.ceil(y1 - y0)}" role="img" aria-label="Resume"{attrs}>'
            f'<path fill="{a}" fill-rule="evenodd" d="{path(main)}"/><path fill="{b}" d="{path(extra)}"/></svg>\n')


def png(main, extra, height, a, b, k=12):
    from PIL import Image, ImageDraw
    y1, y0 = max(s.bounds[3] for s in (main, extra)), min(s.bounds[1] for s in (main, extra)); s = height * k / (y1 - y0)
    w = math.ceil(max(q.bounds[2] for q in (main, extra)) * s / k)
    alpha = {}
    for name, shape in (("a", main), ("b", extra)):
        m = Image.new("L", (w * k, height * k)); d = ImageDraw.Draw(m)
        for p in pieces(shape):
            for i, r in enumerate((p.exterior, *p.interiors)): d.polygon([(x * s, (y1 - y) * s) for x, y in r.coords], fill=0 if i else 255)
        alpha[name] = m.resize((w, height), Image.LANCZOS)
    out = Image.new("RGBA", (w, height), a[:3] + (0,))
    for name, c in (("a", a), ("b", b)):
        layer = Image.new("RGBA", out.size, c[:3] + (0,)); layer.putalpha(alpha[name].point(lambda v: v * c[3] // 255)); out = Image.alpha_composite(out, layer)
    return out


if __name__ == "__main__":
    m, e = shapes()
    (HERE / "logo.svg").write_text(svg(m, e, BLUE, SKY))
    (HERE.parents[1] / "server/logo.svg").write_text(svg(m, e, "currentColor", "var(--main)", ' class="logo"'))
    png(m, e, 22, (255, 255, 255, 255), (255, 255, 255, 150)).save(HERE / "ui" / "logo.png")
    png(m, e, 240, (8, 72, 140, 255), (0, 160, 235, 255), 4).save(HERE.parents[1] / "docs/logo.png")
