"""Los dibujos de las consolas: abierta, cerrada y miniatura. Necesita Pillow.

Cada consola se dibuja una vez con formas simples, y de ahi salen los PNG de la app, el
SVG del panel web (server/consoles.json) y la tabla de la app (app/source/designs.h).
Los resultados estan guardados: solo hay que ejecutarlo si se cambia algo."""
import json, math
from pathlib import Path
from PIL import Image, ImageDraw

HERE = Path(__file__).resolve().parent
SMALL = False  # se esta dibujando la miniatura: sin los detalles finos
INK, GLASS, SCREEN, SHINE = "#1b2029", "#262d38", "#5b7fa3", "#7499bd"


def mix(a, b, t):
    a, b = ([int(c[i:i + 2], 16) for i in (1, 3, 5)] for c in (a, b))
    return "#%02x%02x%02x" % tuple(round(x + (y - x) * t) for x, y in zip(a, b))


def dark(c, t=.18): return mix(c, "#000000", t)
def light(c, t=.25): return mix(c, "#ffffff", t)
def lum(c): return sum(int(c[i:i + 2], 16) * k for i, k in ((1, .3), (3, .59), (5, .11))) / 255


class Art:
    """Lista de formas. at(x, y, s) devuelve otra vista que dibuja aqui, desplazada y a escala."""

    def __init__(self, ops=None, x=0, y=0, s=1):
        self.ops = [] if ops is None else ops
        self.o = (x, y, s)

    def at(self, x, y, s=1):
        ox, oy, os = self.o
        return Art(self.ops, ox + x * os, oy + y * os, os * s)

    def _p(self, x, y): return self.o[0] + x * self.o[2], self.o[1] + y * self.o[2]

    def rect(self, x, y, w, h, r, c):
        s = self.o[2]
        self.ops.append(("rect", *self._p(x, y), w * s, h * s, min(r, w / 2, h / 2) * s, c))

    def disc(self, x, y, r, c): self.ops.append(("disc", *self._p(x, y), r * self.o[2], c))
    def poly(self, pts, c): self.ops.append(("poly", [self._p(*p) for p in pts], c))
    def line(self, pts, w, c): self.ops.append(("line", [self._p(*p) for p in pts], w * self.o[2], c))

    def clip(self, x, y, w, h, r):
        s, inner = self.o[2], []
        self.ops.append(("clip", *self._p(x, y), w * s, h * s, min(r, w / 2, h / 2) * s, inner))
        return Art(inner, *self.o)

    def png(self, w, h, k):
        return paint(self.ops, w * k, h * k, k, 1)

    def svg(self, w, h):
        return f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {w} {h}">{svg(self.ops, [0])}</svg>'


def paint(ops, w, h, k, _):
    im = Image.new("RGBA", (round(w), round(h)), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    for op in ops:
        kind = op[0]
        if kind == "rect":
            _, x, y, a, b, r, c = op
            box = [round(x * k), round(y * k), max(round(x * k), round((x + a) * k) - 1), max(round(y * k), round((y + b) * k) - 1)]
            r = min(round(r * k), (min(box[2] - box[0], box[3] - box[1]) - 3) // 2)  # Pillow falla si queda mas justo
            if r > 0: d.rounded_rectangle(box, r, fill=c)
            else: d.rectangle(box, fill=c)
        elif kind == "disc":
            _, x, y, r, c = op
            d.ellipse([(x - r) * k, (y - r) * k, (x + r) * k - 1, (y + r) * k - 1], fill=c)
        elif kind == "poly":
            d.polygon([(x * k, y * k) for x, y in op[1]], fill=op[2])
        elif kind == "line":
            _, pts, t, c = op
            d.line([(x * k, y * k) for x, y in pts], fill=c, width=max(1, round(t * k)), joint="curve")
            for x, y in pts:
                d.ellipse([(x - t / 2) * k, (y - t / 2) * k, (x + t / 2) * k - 1, (y + t / 2) * k - 1], fill=c)
        else:
            _, x, y, a, b, r, inner = op
            mask = Image.new("L", im.size, 0)
            ImageDraw.Draw(mask).rounded_rectangle([x * k, y * k, (x + a) * k - 1, (y + b) * k - 1], r * k, fill=255)
            top = paint(inner, w, h, k, 1)
            mask = Image.composite(top.getchannel("A"), Image.new("L", im.size, 0), mask)
            im.paste(top, (0, 0), mask)
    return im


def svg(ops, n):
    f = lambda v: f"{v:.2f}".rstrip("0").rstrip(".")
    out = []
    for op in ops:
        kind = op[0]
        if kind == "rect":
            out.append('<rect x="%s" y="%s" width="%s" height="%s" rx="%s" fill="%s"/>' % (*map(f, op[1:6]), op[6]))
        elif kind == "disc":
            out.append('<circle cx="%s" cy="%s" r="%s" fill="%s"/>' % (*map(f, op[1:4]), op[4]))
        elif kind in ("poly", "line"):
            pts = " ".join(f"{f(x)},{f(y)}" for x, y in op[1])
            out.append(f'<polygon points="{pts}" fill="{op[2]}"/>' if kind == "poly" else
                       f'<polyline points="{pts}" fill="none" stroke="{op[3]}" stroke-width="{f(op[2])}" '
                       'stroke-linecap="round" stroke-linejoin="round"/>')
        else:
            n[0] += 1
            i = f"cID{n[0]}"  # el panel cambia ID por algo unico: puede haber varios en la pagina
            out.append(f'<clipPath id="{i}">' + svg([("rect", *op[1:6], "#000")], n) + f'</clipPath><g clip-path="url(#{i})">{svg(op[6], n)}</g>')
    return "".join(out)


# ---- Motivos de la tapa. Centrados en 0,0 y de unos 60x40 ----

def oval(cx, cy, rx, ry, a=0, b=360, step=12):
    return [(cx + rx * math.cos(math.radians(t)), cy + ry * math.sin(math.radians(t))) for t in range(a, b, step)]


def m_majora(a):
    """El grabado negro sobre la tapa dorada. Puntos medidos en una foto (4.5 por mm)."""
    ink, gold = "#2b210e", "#bf9d3f"
    k = a.at(0, 0, 1 / 4.5)
    both = lambda pts, c: [k.poly([(s * x, y) for x, y in pts], c) for s in (-1, 1)]
    both([(58, -164), (50, -96), (76, -100)], ink)                                            # cuernos
    for spike in ([(100, -26), (165, 8), (96, 6)], [(94, 4), (145, 52), (76, 26)],            # puas
                  [(80, 20), (112, 92), (50, 40)], [(58, 34), (68, 126), (20, 66)]): both(spike, ink)
    half = [(0, -76), (26, -92), (64, -100), (96, -84), (111, -52), (109, -12), (94, 26), (64, 60), (32, 86), (0, 97)]
    face = half + [(-x, y) for x, y in half[-2:0:-1]]
    k.poly(face, ink)
    both([(8, -66), (30, -83), (62, -90), (90, -76), (102, -50), (100, -14), (86, 18), (58, 34), (24, 22), (9, -8)], gold)
    both([(20, 44), (44, 48), (34, 66), (14, 78)], gold)
    both([(17, -50), (44, -72), (74, -64), (88, -36), (82, 2), (58, 20), (30, 12), (16, -14)], ink)
    for s in (-1, 1):
        x = s * 51
        k.disc(x, -21, 30, gold); k.disc(x, -21, 11, ink); k.disc(x, -21, 7.5, gold); k.disc(x, -21, 3.5, ink)
        if not SMALL:
            for t in range(4): k.line([(s * (36 + t * 16), -88 + t * 2.5), (s * (37 + t * 16), -79 + t * 4)], 4, ink)
    k.poly([(0, 24), (13, 48), (0, 62), (-13, 48)], gold)
    if SMALL: return
    # Una mascara en cada esquina (deku, zora, goron, deidad fiera) entre enredaderas.
    for sx, sy in ((-1, -1), (1, -1), (-1, 1), (1, 1)):
        c = lambda pts: [(sx * x, sy * y) for x, y in pts]
        k.line(c([(172, 134), (206, 146), (238, 128), (268, 138), (300, 134)]), 5, ink)
        k.line(c([(302, 24), (310, 50), (296, 76), (307, 104), (300, 134)]), 5, ink)
        for x, y, r in ((186, 128, 9), (214, 134, 11), (240, 142, 9), (298, 40, 9), (312, 66, 9), (292, 92, 11)):
            k.disc(sx * x, sy * y, r, ink); k.disc(sx * (x + 2), sy * (y - 2), r * .5, gold)
        k.disc(sx * 270, sy * 106, 29, ink)
    for s in (-1, 1): k.poly([(-270, -122), (-270 + s * 34, -142), (-270 + s * 10, -154)], ink)
    for s in (-1, 1): k.disc(-270 + s * 11, -112, 7, gold)
    k.disc(-270, -92, 9, gold); k.disc(-270, -92, 4.5, ink)
    k.poly([(262, -84), (212, -92), (258, -104)], ink); k.poly([(284, -116), (322, -132), (292, -94)], ink)
    k.poly([(252, -122), (290, -118), (276, -84)], gold); k.disc(268, -108, 5, ink)
    k.disc(-270, 108, 21, gold); k.disc(-279, 102, 5, ink); k.disc(-260, 102, 5, ink); k.line([(-282, 117), (-258, 117)], 4, ink)
    k.poly([(252, 92), (288, 92), (282, 122), (270, 132), (258, 122)], gold)
    for s in (-1, 1): k.line([(270 + s * 5, 106), (270 + s * 14, 101)], 4.5, ink)
    k.line([(264, 119), (276, 119)], 3.5, ink); k.poly([(262, 92), (278, 92), (270, 104)], ink)


def m_triforce(a, c="#e9c34b", s=1.0):
    h = 15 * s
    for x, y in ((0, -h), (-8.7 * s, 0), (8.7 * s, 0)):
        a.poly([(x, y), (x + 8.2 * s, y + h - 1), (x - 8.2 * s, y + h - 1)], c)


def m_hanafuda(a):
    """Placa n.o 071, "Mario Hanafuda". Coordenadas de la foto de Nintendo: 565x240, sin centrar."""
    red, cream, coal, ink, yellow, green = "#d9312b", "#efebe1", "#4a4c50", "#17171a", "#f3c41f", "#1f9c40"
    o = 5
    def blob(pts, c): a.poly(pts, c); a.line(pts + pts[:1], o, ink)
    def ring(cx, cy, r, n, w, colors, turn=0):  # petalos
        for i in range(n):
            t = math.tau * i / n + turn
            u, v = math.cos(t), math.sin(t)
            tip = [(cx + u * r * f - v * w * g, cy + v * r * f + u * w * g) for f, g in ((.2, .3), (.75, 1), (1, .35), (1, -.35), (.75, -1), (.2, -.3))]
            a.poly(tip, colors[i % 2]); a.line(tip + tip[:1], 2.4, ink)
    a.rect(0, 0, 565, 240, 0, cream)
    # Nubes rojas de la izquierda.
    cloud = [(-10, -10), (134, -10), (132, 22), (112, 36), (88, 26), (74, 46), (48, 58), (44, 78), (62, 92), (68, 122), (60, 146), (44, 154), (56, 182), (48, 212), (22, 226), (-10, 224)]
    blob(cloud, red)
    for pts in ([(128, 12), (108, 20), (90, 10)], [(84, 26), (60, 22), (50, 40), (30, 44)], [(58, 100), (40, 92), (26, 104), (34, 120)], [(50, 150), (34, 140), (20, 150)], [(48, 190), (30, 184), (20, 200), (32, 210)]):
        a.line(pts, 4, ink)
    # Monte amarillo y ladera negra; la tuberia sale de ella.
    blob([(434, 88), (446, 40), (470, -6), (580, -6), (580, 30), (500, 70), (470, 96)], yellow)
    for x in (462, 482, 502): a.line([(x, 10), (x - 10, 56)], 4, ink)
    blob([(458, 110), (490, 74), (526, 52), (580, 6), (580, 250), (470, 250)], coal)
    # Tallos y hojas.
    a.line([(494, 158), (456, 140), (430, 116), (412, 108)], 22, ink); a.line([(494, 158), (456, 140), (430, 116), (412, 108)], 14, coal)
    a.line([(258, 34), (290, 44), (330, 34)], 18, ink); a.line([(258, 34), (290, 44), (330, 34)], 11, coal)
    def leaf(pts, veins):
        blob(pts, coal)
        for v in veins: a.line(v, 3, ink)
    leaf([(280, 36), (274, 8), (292, -6), (310, 10), (304, 38), (318, 62), (306, 84), (286, 80), (280, 58)], [[(293, 2), (292, 40), (300, 74)]])
    leaf([(258, 142), (236, 120), (212, 138), (188, 128), (184, 156), (170, 178), (182, 204), (206, 214), (236, 210), (262, 190)], [[(256, 176), (218, 170), (194, 150)], [(222, 171), (196, 192)]])
    leaf([(262, 150), (250, 122), (268, 102), (292, 112), (312, 100), (326, 124), (314, 150)], [[(286, 148), (284, 120)]])
    leaf([(352, 190), (350, 150), (370, 132), (396, 140), (420, 132), (430, 160), (444, 184), (424, 214), (392, 220), (366, 212)], [[(362, 188), (398, 176), (424, 158)], [(394, 178), (418, 200)]])
    # Tuberia verde, tumbada hacia la izquierda.
    turn = lambda cx, cy, rx, ry, t: [(cx + rx * math.cos(q) * math.cos(t) - ry * math.sin(q) * math.sin(t), cy + rx * math.cos(q) * math.sin(t) + ry * math.sin(q) * math.cos(t)) for q in (math.tau * i / 28 for i in range(28))]
    blob([(470, 84), (520, 70), (580, 66), (580, 236), (500, 236), (452, 222)], green)
    a.poly([(528, 112), (580, 122), (580, 146), (530, 134)], cream)
    blob(turn(487, 154, 34, 80, .32), green); blob(turn(489, 156, 20, 60, .32), coal)
    a.line([(500, 172), (478, 152), (446, 134)], 20, ink); a.line([(500, 172), (478, 152), (446, 134)], 12, coal)
    # Hoja roja con su letrero.
    blob([(414, 0), (424, 34), (418, 70), (388, 116), (344, 146), (312, 152), (306, 120), (322, 78), (356, 32)], red)
    for pts in ([(352, 58), (378, 44), (386, 62)], [(364, 40), (358, 84), (380, 92)], [(338, 98), (362, 92), (350, 118)], [(330, 116), (344, 126)]): a.line(pts, 6, ink)
    # Crisantemos.
    ring(142, 172, 58, 9, 8, (yellow, red), 3.6); a.poly([(150, 178), (196, 150), (204, 166), (160, 190)], coal)
    ring(308, 184, 68, 20, 11, (red, yellow)); ring(308, 184, 48, 14, 10, (yellow, red), .2); ring(308, 184, 28, 9, 8, (red, yellow), .1)
    a.disc(308, 184, 7, ink); a.disc(308, 184, 4, yellow)
    # Planta Pirana.
    a.disc(212, 74, 55, ink); a.disc(212, 74, 50, red)
    for x, y, r in ((216, 40, 11), (248, 62, 11), (238, 100, 12), (206, 72, 10), (186, 42, 7), (212, 112, 8)): a.disc(x, y, r, cream)
    mouth = [(142, 26), (158, 20), (172, 40), (182, 70), (190, 102), (196, 134), (182, 144), (168, 124), (160, 96), (138, 62), (130, 42)]
    blob(mouth, cream)
    for t in ([(138, 60), (114, 54), (144, 74)], [(154, 86), (132, 90), (160, 99)], [(164, 114), (146, 126), (171, 128)]): blob(t, cream)


def m_leaf(a, c="#4aa355"):
    a.poly([(0, 16), (-3, 9), (-15, 9), (-19, -1), (-12, -13), (-2, -15), (1, -8), (5, -15), (14, -11), (19, 1), (13, 10), (4, 9), (3, 16)], c)
    a.line([(1, 12), (1, -4)], 1.8, light(c, .5))
    for s in (-1, 1): a.line([(1, 4), (1 + s * 8, -2)], 1.5, light(c, .5))


def m_pikachu(a, y="#f7cf3c"):
    for s in (-1, 1):
        a.poly([(s * 7, -9), (s * 24, -24), (s * 15, -3)], y); a.poly([(s * 24, -24), (s * 16.5, -17.4), (s * 20, -14.2)], INK)
    a.poly(oval(0, 3, 18, 15), y)
    for s in (-1, 1):
        a.disc(s * 7, -1, 2.6, INK); a.disc(s * 7.8, -2, .9, "#ffffff"); a.disc(s * 12.5, 7, 3.7, "#e04b37")
    a.line([(-4, 6), (-2, 8), (0, 6), (2, 8), (4, 6)], 1.2, INK)


def m_ball(a):
    a.disc(0, 0, 17, INK); c = a.clip(-15.4, -15.4, 30.8, 30.8, 15.4)
    c.rect(-16, -16, 32, 16, 0, "#e2433c"); c.rect(-16, 0, 32, 16, 0, "#f7f7f5")
    a.rect(-16, -1.6, 32, 3.2, 0, INK); a.disc(0, 0, 5.6, INK); a.disc(0, 0, 3.6, "#ffffff")


def m_shield(a):
    out = [(-15, -15), (-6, -18), (0, -15.5), (6, -18), (15, -15), (16, 2), (10, 13), (0, 20), (-10, 13), (-16, 2)]
    a.poly(out, "#c9d2dc"); a.poly([(x * .86, y * .86) for x, y in out], "#2a56a8")
    m_triforce(a.at(0, -3), s=.48)
    a.poly([(0, 6), (9, 1), (6, 9), (0, 14), (-6, 9), (-9, 1)], "#c5332e")


def m_snes(a):
    a.rect(-30, -9, 60, 18, 3, "#8d8b99")
    for x, y, c in ((0, -6, "#5b6fb5"), (6, 0, "#c33d42"), (0, 6, "#d9b03a"), (-6, 0, "#3f8f5b")): a.disc(17 + x, y * .95, 3, c)
    a.rect(-24, -2.2, 13, 4.4, .8, INK); a.rect(-19.7, -6.5, 4.4, 13, .8, INK)


def m_galaxy(a):
    a.disc(-20, 4, 13, "#7a55c7"); a.disc(-13, 2, 11, "#9a72dc"); a.disc(16, -6, 12, "#4a5fc0"); a.disc(9, -3, 9, "#7a55c7")
    for x, y, r in ((-28, -12, 1.2), (-16, 6, 1.6), (-6, -13, 1), (3, 9, 1.3), (14, -8, 1.7), (25, 8, 1.1), (30, -14, 1.3), (-33, 12, 1)): a.disc(x, y, r, "#ffffff")


def m_eclipse(a):
    gold = "#d9a93c"
    for t in range(0, 360, 30):
        x, y = math.cos(math.radians(t)), math.sin(math.radians(t))
        a.poly([(11 * x - 2.6 * y, 11 * y + 2.6 * x), (19 * x, 19 * y), (11 * x + 2.6 * y, 11 * y - 2.6 * x)], gold)
    a.disc(0, 0, 12, gold); a.disc(3.5, -2, 9.8, "#2c3f8f")


def m_mario(a):
    a.poly(oval(0, 2, 20, 13, 180, 361) + [(24, 5), (-20, 5)], "#d8342c"); a.disc(1, -4, 5, "#ffffff")
    a.poly([(-2, -1.5), (-2, -6.5), (-.3, -6.5), (1, -4), (2.3, -6.5), (4, -6.5), (4, -1.5), (2.6, -1.5), (2.6, -4), (1, -1.6), (-.6, -4), (-.6, -1.5)], "#d8342c")
    a.rect(-18, 6, 36, 3.4, 1.7, "#8f1f1a")


def m_luigi(a):
    a.disc(0, 0, 15, "#ffffff"); a.disc(0, 0, 12.6, "#2f9a4a")
    a.rect(-5, -8, 3.6, 15, .6, "#ffffff"); a.rect(-5, 3.6, 10.5, 3.6, .6, "#ffffff")


# ---- Consolas. Medidas aproximadas en milimetros, por mitad ----

GEO = {  # ancho, alto de cada mitad, radio, pantalla de arriba, pantalla de abajo
    0: (134, 72, 6, (77, 46), (61, 46)), 1: (156, 88, 15, (106, 64), (84, 64)), 2: (142, 78, 9, (85, 51), (68, 51)),
    3: (144, 127, 7, (77, 46), (61, 46)), 4: (160, 90, 15, (106, 64), (84, 64)), 5: (160, 84, 9, (106, 64), (84, 64)),
}
ABXY = ("#d6453f", "#e6b93a", "#3f77c4", "#3f9a58")  # A B X Y de la New 3DS


def screen(a, x, y, w, h):
    a.rect(x, y, w, h, 1.5, SCREEN)
    c = a.clip(x, y, w, h, 1.5)
    c.poly([(x + w * .55, y), (x + w * .8, y), (x + w * .45, y + h), (x + w * .2, y + h)], SHINE)


def controls(a, model, p, w, top, h, sw):
    """Botones a los lados de la pantalla de abajo. top: donde empieza esa mitad."""
    btn, mid = p["btn"], (w - sw) / 4
    key = mix(p["body"], "#000000" if lum(p["body"]) > .45 else "#ffffff", .32)
    a.disc(mid, top + h * .27, 8.6, key); a.disc(mid, top + h * .27, 6.2, "#8f969f" if model in (2, 4, 5) else btn)
    y = top + h * .62
    a.rect(mid - 8, y - 2.7, 16, 5.4, 1, btn); a.rect(mid - 2.7, y - 8, 5.4, 16, 1, btn)
    x, y = w - mid, top + h * .30
    four = ABXY if model == 2 else (p.get("abxy", btn),) * 4
    for (dx, dy), c in zip(((7.2, 0), (0, 7.2), (0, -7.2), (-7.2, 0)), four): a.disc(x + dx, y + dy, 3.7, c)
    if model in (2, 4, 5):
        a.disc(x - 9, y - 11.5, 2.4, "#9aa3b0")
        for dy in (.62, .74): a.disc(x - 2, top + h * dy, 2.2, key)


def opened(a, model, p):
    """Abierta y de frente. Devuelve (ancho, alto)."""
    w, h, r, (tw, th), (bw, bh) = GEO[model]
    edge = lambda c: dark(c, .16) if lum(c) > .2 else light(c, .16)
    if model == 3:
        a.rect(0, 0, w, h, r, p["shell"] if p["shell"] != p["body"] else edge(p["body"]))
        a.rect(4, 3, w - 8, h - 8, r - 2, p["body"])
        a.rect((w - 92) / 2, 5, 92, 56, 4, GLASS); screen(a, (w - tw) / 2, 10, tw, th)
        a.rect((w - 70) / 2, 66, 70, 53, 3, GLASS); screen(a, (w - bw) / 2, 69.5, bw, bh)
        controls(a, 0, p, w, 52, 78, 70)
        a.rect(w / 2 - 5, 120.5, 10, 2, 1, p["btn"])
        return w, h
    body, inner = p["body"], p["inner"]
    axle = p.get("hinge", mix(body, "#ffffff" if lum(body) < .45 else "#000000", .10))
    if model == 5:
        # New 2DS XL: la pantalla es una losa suelta, con todas las esquinas redondas, y el
        # eje es corto y va separado de ella, con la camara en medio.
        gap = 11
        top = h - 4 + gap
        a.rect(0, top, w, h, r + 2, edge(body)); a.rect(0, top, w, h - 3, r + 2, body)
        a.rect(w * .13, top - 9, w * .74, 13, 5.5, edge(axle)); a.rect(w * .13, top - 9, w * .74, 11, 5.5, axle)
        for x in (.21, .79): a.rect(w * x - .6, top - 9, 1.2, 11, 0, dark(axle, .45) if lum(axle) > .2 else "#000000")
        a.disc(w / 2, top - 3.4, 2.6, INK if lum(axle) > .2 else "#565f6d"); a.disc(w / 2, top - 3.4, 1.1, "#7f9fc3")
        a.rect(3, 0, w - 6, h - 6, 11, edge(inner)); a.rect(3, 0, w - 6, h - 7.5, 11, inner)
        a.rect(6, 3, w - 12, h - 13.5, 9, "#cfd2d8" if lum(inner) > .45 else "#121419")
        a.rect((w - tw) / 2 - 2, 6, tw + 4, th + 3, 2.5, GLASS)
        screen(a, (w - tw) / 2, 7.5, tw, th)
    else:
        # Las demas: la pantalla nace del eje, que va de lado a lado con un tope en cada punta.
        top = h + 6
        a.rect(0, top, w, h, r, edge(body)); a.rect(0, top, w, h - 3, r, body)
        a.rect(0, top, w, r + 2, 2.5, body)
        a.rect(0, 0, w, h - 1, r, inner); a.rect(0, h * .5, w, h * .5 - 1, 2.5, inner)
        a.rect((w - tw) / 2 - 7, 6, tw + 14, th + 10, 4, GLASS)
        screen(a, (w - tw) / 2, 11, tw, th)
        spot = mix(inner, "#000000" if lum(inner) > .45 else "#ffffff", .45)
        for s in (-1, 1):  # altavoces
            for dx, dy in ((0, -4), (-4, 0), (0, 0), (4, 0), (0, 4)): a.disc(w / 2 + s * (tw / 2 + 7 + (w - tw - 14) / 4) + dx, h * .45 + dy, .9, spot)
        a.disc(w / 2, 3.2, 1.7, INK if lum(inner) > .2 else "#667080")
        a.rect(1, h - 5, w - 2, 12, 5, dark(axle, .22) if lum(axle) > .1 else light(axle, .08)); a.rect(1, h - 5, w - 2, 9.5, 4.5, axle)
        seam = dark(axle, .4) if lum(axle) > .25 else "#000000"
        for x in (.105, .895): a.rect(w * x - .7, h - 5, 1.4, 12, 0, seam)
    a.rect((w - bw) / 2 - 4, top + 7, bw + 8, bh + 7, 3, GLASS)
    screen(a, (w - bw) / 2, top + 10.5, bw, bh)
    controls(a, model, p, w, top, h, bw + 8)
    a.rect(w / 2 - 7, top + h - 9 + (h > 80) * 2, 14, 3, 1.5, mix(body, "#000000" if lum(body) > .45 else "#ffffff", .3))
    return w, top + h


def closed(a, model, p):
    """Cerrada, vista por fuera: el eje arriba y las camaras abajo. La 2DS, por detras.
    Con "plate" (carcasas de New 3DS) el dibujo se ve del derecho con el eje abajo."""
    w, h, r, _, _ = GEO[model]
    shell, under = p["shell"], p.get("under", p["body"])
    low = dark(under, .14) if lum(under) > .2 else light(under, .14)
    if model == 3:
        h = 92
        a.rect(4, 0, 22, 12, 4, dark(under, .3)); a.rect(w - 26, 0, 22, 12, 4, dark(under, .3))
        a.rect(0, 5, w, h, r, low); a.rect(0, 2, w, h - 1, r, shell)
        a.clip(0, 2, w, h - 1, r).poly([(w * .62, 0), (w, 0), (w, h * .55)], light(shell, .10))
        for s in (-1, 1): a.disc(w / 2 + s * 17, 11, 4.4, INK); a.disc(w / 2 + s * 17, 11, 2, "#6f8fb3")
        return w, h + 5
    if model == 5:
        # Tapa estriada dentro de un marco, que es lo que lleva el otro color.
        a.rect(0, 4, w, h, r + 3, low); a.rect(0, 0, w, h, r + 3, p.get("rim", shell))
        c = a.clip(5, 5, w - 10, h - 10, r - 1)
        c.rect(5, 5, w - 10, h - 10, 0, shell)
        if not p.get("motif"):
            for i in range(-18, 38): c.line([(i * 4.6, 0), (i * 4.6 + 60, h)], 1.1, light(shell, .10) if lum(shell) < .5 else dark(shell, .06))
        else: p["motif"](c.at(w / 2, h / 2 + p.get("dy", 0), h / 90 * p.get("size", 1.45)))
        return w, h + 4
    up, bar, cam = p.get("plate"), 10, 7
    axle = p.get("hinge", mix(under, "#ffffff" if lum(under) < .45 else "#000000", .10))
    lid = h - 9
    y0 = 0 if up else bar - 2                       # donde empieza la tapa
    ax = lid - 2 if up else 0                       # y el eje
    a.rect(0, y0 + 3, w, lid, r, low)
    a.rect(1, ax, w - 2, bar + 2, 3.5, axle)
    seam = dark(axle, .4) if lum(axle) > .25 else "#000000"
    for x in (.105, .895): a.rect(w * x - .6, ax, 1.2, bar + 2, 0, seam)
    face = under if up else shell
    a.rect(0, y0, w, lid, r, face)
    a.rect(0, y0 + (lid / 2 if up else 0), w, lid / 2, 2, face)  # del lado del eje, esquinas vivas
    if up:
        ph = w * 240 / 565
        up(a.clip(0, lid - ph, w, ph, .1).at(0, lid - ph, w / 565))
    else:
        c = a.clip(0, y0, w, lid, r)
        c.poly([(w * .62, y0), (w, y0), (w, y0 + lid * .5)], light(shell, .10))
        a.rect(0, y0, w, 1.2, 0, light(shell, .3))
    cy = cam - 2.6 if up else y0 + lid - cam
    eye = INK if lum(face) > .16 else "#5a6372"
    for s in (-1, 1): a.disc(w / 2 + s * 18, cy, 2.9, eye); a.disc(w / 2 + s * 18, cy, 1.3, "#7f9fc3")
    if p.get("motif"): p["motif"](a.at(w / 2, y0 + lid * .47 + p.get("dy", 0), h / 90 * p.get("size", 1.45) * (1.32 if SMALL and p.get("zoom") else 1)))
    return w, h + 3 + (2 if up else 0)


# ---- Catalogo ----

WHITE, BLACK, GREY = "#f1f3f5", "#23262d", "#a9b0ba"


def one(c, btn=None, **k):  # todo del mismo color
    return dict(shell=c, inner=c, body=c, btn=btn or (dark(c, .22) if lum(c) > .3 else light(c, .28)), **k)


def duo(c, body=BLACK, **k):  # tapa de color y por dentro otro
    return dict(shell=c, inner=body, body=body, btn=dark(body, .22) if lum(body) > .3 else light(body, .28), **k)


CATALOG = [
    # modelo, identificador, nombre, dibujo
    (0, "3ds-blanca", "Blanca", one(WHITE)),
    (0, "3ds-negra", "Negra", one(BLACK)),
    (0, "3ds-azul", "Azul aqua", one("#1f8fa8")),
    (0, "3ds-roja", "Roja", one("#c62f35")),
    (0, "3ds-rosa", "Rosa", one("#eda9bd")),
    (0, "3ds-morada", "Morada", one("#5a3f93")),
    (0, "3ds-zelda25", "Zelda 25 aniversario", one(BLACK, motif=m_triforce, size=1.7)),
    (1, "3dsxl-blanca", "Blanca", one(WHITE)),
    (1, "3dsxl-negra", "Negra", one(BLACK)),
    (1, "3dsxl-azul", "Azul y negra", duo("#2a55a5")),
    (1, "3dsxl-roja", "Roja y negra", duo("#c3292f")),
    (1, "3dsxl-plata", "Plata y negra", duo("#b9bec6")),
    (1, "3dsxl-rosa", "Rosa y blanca", duo("#ee9fb8", WHITE)),
    (1, "3dsxl-pikachu", "Pikachu", duo("#f7cf3c", WHITE, motif=lambda a: m_pikachu(a, "#fbe07a"))),
    (1, "3dsxl-animalcrossing", "Animal Crossing", one(WHITE, motif=m_leaf)),
    (1, "3dsxl-zelda", "Zelda: A Link Between Worlds", duo("#c79a3a", motif=lambda a: m_triforce(a, "#2a2112"), size=1.9)),
    (1, "3dsxl-luigi", "Año de Luigi", duo("#b9bec6", motif=m_luigi)),
    (2, "new3ds-blanca", "Blanca", one(WHITE)),
    (2, "new3ds-negra", "Negra", one(BLACK)),
    (2, "new3ds-hanafuda", "Negra, placa Hanafuda", dict(shell="#efebe1", inner=BLACK, body=BLACK, btn=light(BLACK, .28), plate=m_hanafuda)),
    (2, "new3ds-mario", "Carcasa Mario", dict(shell="#f4f1e8", inner=WHITE, body=WHITE, btn=dark(WHITE, .22), motif=m_mario, size=1.7)),
    (2, "new3ds-animalcrossing", "Carcasa Animal Crossing", dict(shell="#bfe0c4", inner=WHITE, body=WHITE, btn=dark(WHITE, .22), motif=m_leaf)),
    (2, "new3ds-pokemon", "Carcasa Pokémon", dict(shell="#6bb3dd", inner=WHITE, body=WHITE, btn=dark(WHITE, .22), motif=m_ball, size=1.6)),
    (3, "2ds-azul", "Negra y azul", dict(shell="#2c8fd0", inner=BLACK, body=BLACK, btn=GREY, under=BLACK)),
    (3, "2ds-roja", "Negra y roja", dict(shell="#cc3336", inner=BLACK, body=BLACK, btn=GREY, under=BLACK)),
    (3, "2ds-blanca", "Blanca y roja", dict(shell="#cc3336", inner=WHITE, body=WHITE, btn="#cc3336", under=WHITE)),
    (3, "2ds-rosa", "Rosa y blanca", dict(shell=WHITE, inner="#e96f9d", body="#e96f9d", btn=WHITE, under="#e96f9d")),
    (3, "2ds-cristal", "Azul transparente", one("#5fb4d8", btn=WHITE)),
    (4, "new3dsxl-majora", "Majora's Mask", dict(shell="#bf9d3f", inner=BLACK, body=BLACK, btn=light(BLACK, .28), motif=m_majora, size=1, zoom=True)),
    (4, "new3dsxl-negra", "Negra metálica", one("#30343d")),
    (4, "new3dsxl-azul", "Azul metálica", duo("#2f5fae")),
    (4, "new3dsxl-roja", "Roja", duo("#bf2c34")),
    (4, "new3dsxl-blanca", "Blanca perla", one(WHITE)),
    (4, "new3dsxl-rosa", "Rosa y blanca", duo("#ec9cb6", WHITE)),
    (4, "new3dsxl-galaxia", "Galaxia", duo("#2e2a6b", motif=m_galaxy, size=1.7)),
    (4, "new3dsxl-hyrule", "Hyrule dorada", duo("#d0a13d", motif=lambda a: m_triforce(a, "#7d5714"), size=1.8)),
    (4, "new3dsxl-pokemon", "Solgaleo y Lunala", one(BLACK, motif=m_eclipse, size=1.7)),
    (4, "new3dsxl-snes", "Super Nintendo", dict(shell="#cfced6", inner="#cfced6", body="#cfced6", btn="#77758a", abxy="#6d5fa8", motif=m_snes, size=1.6)),
    (4, "new3dsxl-pikachu", "Pikachu", duo("#f7cf3c", motif=lambda a: m_pikachu(a, "#fbe07a"))),
    (5, "new2dsxl-turquesa", "Negra y turquesa", dict(shell="#22252b", inner="#22252b", body="#22252b", btn="#19b3c4", rim="#19b3c4")),
    (5, "new2dsxl-naranja", "Blanca y naranja", dict(shell=WHITE, inner=WHITE, body=WHITE, btn="#ee7a30", rim="#ee7a30")),
    (5, "new2dsxl-lavanda", "Lavanda y blanca", dict(shell="#b9a5dd", inner=WHITE, body=WHITE, btn="#b9a5dd", rim=WHITE)),
    (5, "new2dsxl-lima", "Negra y lima", dict(shell="#22252b", inner="#22252b", body="#22252b", btn="#9ccb3b", rim="#9ccb3b")),
    (5, "new2dsxl-pokeball", "Poké Ball", dict(shell="#d63c37", inner=BLACK, body=BLACK, btn=GREY, rim=INK, motif=m_ball, size=1.5)),
    (5, "new2dsxl-hyliano", "Escudo Hyliano", dict(shell="#5d6b7e", inner=BLACK, body=BLACK, btn=GREY, rim="#c79a3a", motif=m_shield, size=1.55)),
    (5, "new2dsxl-pikachu", "Pikachu", dict(shell="#f7cf3c", inner=BLACK, body=BLACK, btn="#f7cf3c", rim="#3a2a1c", motif=lambda a: m_pikachu(a, "#fbe07a"))),
]
BIG, MINI = (232, 104), (48, 48)


def fit(draw, model, p, box):
    """Dibuja centrado en box = (x, y, w, h)."""
    w, h = draw(Art(), model, p)
    x, y, bw, bh = box
    s = min(bw / w, bh / h)
    return lambda art: draw(art.at(x + (bw - w * s) / 2, y + (bh - h * s) / 2, s), model, p)


def main():
    global SMALL
    for d in ("big", "mini"): (HERE / "consoles" / d).mkdir(parents=True, exist_ok=True)
    web, rows = {}, []
    names = ("3DS", "3DS XL", "New 3DS", "2DS", "New 3DS XL", "New 2DS XL")
    for model, slug, name, p in CATALOG:
        big, mini = Art(), Art()
        fit(closed, model, p, (2, 14, 128, 80))(big)
        fit(opened, model, p, (138, 1, 92, 102))(big)
        # La miniatura ensena la tapa si es lo que la distingue; si no, la consola abierta.
        view = closed if p.get("motif") or p.get("plate") or (p["shell"] != p["inner"] and model != 3) else opened
        SMALL = True
        fit(view, model, p, (1, 1, 46, 46))(mini)
        SMALL = False
        big.png(*BIG, 8).resize(BIG, Image.LANCZOS).save(HERE / "consoles/big" / f"{slug}.png")
        mini.png(*MINI, 16).resize(MINI, Image.LANCZOS).save(HERE / "consoles/mini" / f"{slug}.png")
        web[slug] = {"name": f"{names[model]} · {name}", "svg": mini.svg(*MINI)}
        rows.append(f'    {{{model}, "{slug}", "{name}"}},')
    out = json.dumps(web, ensure_ascii=False, indent=0) + "\n"
    (HERE.parents[1] / "server/consoles.json").write_text(out)
    (HERE.parent / "source/designs.h").write_text(
        "// Generado por app/art/consoles.py. El orden es el de las miniaturas en consoles.t3x.\n#pragma once\n"
        "typedef struct { unsigned char model; const char *slug, *name; } Design; // model: el de CFGU_GetSystemModel\n"
        f"#define DESIGN_COUNT {len(rows)}\nstatic const Design g_designs[DESIGN_COUNT] = {{\n" + "\n".join(rows) + "\n};\n")


if __name__ == "__main__":
    main()
