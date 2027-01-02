"""Draws the HOME menu icon, the banner's sound and the app's icons (the banner itself: banner3d.py). Needs Pillow.
The results are stored in this folder: only run it when something changes."""
import math, struct, wave
from pathlib import Path
from PIL import Image, ImageChops, ImageDraw, ImageFilter

HERE = Path(__file__).resolve().parent
K = 16  # drawn 16 times larger and scaled down, for smooth edges
WHITE = (255, 255, 255, 255)


class Pen:
    """Coordinates in final pixels."""

    def __init__(self, w, h=None, bg=(255, 255, 255, 0)):
        self.size = (w, h or w)
        self.im = Image.new("RGBA", (w * K, (h or w) * K), bg)
        self.d = ImageDraw.Draw(self.im)

    def disc(self, x, y, r, c=WHITE):
        self.d.ellipse([(x - r) * K, (y - r) * K, (x + r) * K - 1, (y + r) * K - 1], fill=c)

    def box(self, x, y, w, h, r, c=WHITE):
        self.d.rounded_rectangle([x * K, y * K, (x + w) * K - 1, (y + h) * K - 1], r * K, fill=c)

    def poly(self, pts, c=WHITE):
        self.d.polygon([(x * K, y * K) for x, y in pts], fill=c)

    def line(self, pts, w, c=WHITE):
        self.d.line([(x * K, y * K) for x, y in pts], fill=c, width=int(w * K), joint="curve")
        for x, y in (pts[0], pts[-1]):
            self.disc(x, y, w / 2, c)

    def arc(self, x, y, r, a, b, w, c=WHITE):
        self.line([(x + r * math.cos(math.radians(t)), y + r * math.sin(math.radians(t))) for t in range(a, b + 1, 3)], w, c)

    def cloud(self, x, y, s, c=WHITE):  # s = width
        self.disc(x + .24 * s, y + .44 * s, .19 * s, c)
        self.disc(x + .50 * s, y + .30 * s, .27 * s, c)
        self.disc(x + .78 * s, y + .42 * s, .21 * s, c)
        self.box(x + .24 * s, y + .33 * s, .54 * s, .30 * s, .05 * s, c)

    def arrow(self, x, y, h, up, w, c=WHITE):
        """Vertical arrow centred on x, starting at y, h tall."""
        a, b = (y, y + h) if up else (y + h, y)
        k = h * .42 * (1 if up else -1)
        self.line([(x, a), (x, b)], w, c)
        self.line([(x - abs(k), a + k), (x, a), (x + abs(k), a + k)], w, c)

    def image(self):
        return self.im.resize(self.size, Image.LANCZOS)


def star(p, x, y, r, c=WHITE):
    p.poly([(x + (r if i % 2 == 0 else r * .45) * math.sin(i * math.pi / 5),
             y - (r if i % 2 == 0 else r * .45) * math.cos(i * math.pi / 5)) for i in range(10)], c)


def ui():
    out = {}
    p = Pen(48); p.disc(24, 24, 23.5); out["dot"] = p
    p = Pen(50); p.line([(13.5, 26), (21.5, 34), (37, 17)], 5); out["done"] = p
    p = Pen(24); p.cloud(1, 3.5, 22); out["cloud"] = p
    p = Pen(24); p.line([(6, 12.5), (10.5, 17), (18.5, 8)], 3); out["check"] = p
    p = Pen(24); p.line([(12, 5), (12, 13)], 3); p.disc(12, 18.3, 1.9); out["warn"] = p
    p = Pen(24); p.arrow(12, 5, 14, True, 2.8); out["up"] = p
    p = Pen(24); p.arrow(12, 5, 14, False, 2.8); out["down"] = p
    p = Pen(24); star(p, 12, 12.8, 11.3); out["star"] = p
    p = Pen(24); p.arc(12, 12, 9, 0, 360, 2.4); p.line([(12, 7), (12, 12.5), (15.6, 14.5)], 2.2); out["clock"] = p
    p = Pen(24)
    for i in range(8):
        a = i * math.pi / 4
        p.line([(12 + 6 * math.cos(a), 12 + 6 * math.sin(a)), (12 + 9.4 * math.cos(a), 12 + 9.4 * math.sin(a))], 3.6)
    p.disc(12, 12, 7.6); p.disc(12, 12, 3.4, (255, 255, 255, 0)); out["gear"] = p
    p = Pen(24)
    p.arc(12, 12, 8, 200, 335, 2.5); p.arc(12, 12, 8, 20, 155, 2.5)
    p.poly([(21.8, 4.2), (21.4, 11.6), (15, 8.6)]); p.poly([(2.2, 19.8), (2.6, 12.4), (9, 15.4)]); out["sync"] = p
    p = Pen(24); p.arc(12.5, 13, 7, -120, 130, 2.6); p.poly([(9.8, 1.2), (10.2, 11), (2.6, 6.6)]); out["undo"] = p
    p = Pen(24)
    for y in (3.5, 13):
        p.box(2.5, y, 19, 7.5, 2); p.disc(6.8, y + 3.75, 1.4, (255, 255, 255, 0)); p.box(11, y + 3, 7, 1.5, .7, (255, 255, 255, 0))
    out["server"] = p
    p = Pen(24); p.line([(9.2, 14.8), (14.8, 9.2)], 2.4)
    p.d.arc([1.5 * K, 9.5 * K, 14.5 * K, 22.5 * K], 40, 250, fill=WHITE, width=int(2.4 * K))
    p.d.arc([9.5 * K, 1.5 * K, 22.5 * K, 14.5 * K], 220, 430, fill=WHITE, width=int(2.4 * K)); out["link"] = p
    p = Pen(24); p.arc(12, 12.8, 8, -50, 230, 2.6); p.line([(12, 3), (12, 11)], 2.6); out["power"] = p
    p = Pen(24)
    p.box(2, 6, 20, 12, 5.5); p.box(5, 11, 5.4, 2, .4, (255, 255, 255, 0)); p.box(6.7, 9.3, 2, 5.4, .4, (255, 255, 255, 0))
    p.disc(15, 13.4, 1.3, (255, 255, 255, 0)); p.disc(18, 10.6, 1.3, (255, 255, 255, 0)); out["game"] = p
    p = Pen(24); p.disc(12, 10.5, 6.6); p.box(5.4, 10, 13.2, 7, .5); p.box(3.5, 16, 17, 2.6, 1.3); p.disc(12, 4, 1.8); p.disc(12, 20.4, 2.2)
    out["bell"] = p
    hole = (255, 255, 255, 0)
    p = Pen(24); p.box(3.5, 1.5, 17, 10, 2); p.box(3.5, 12.5, 17, 10, 2); p.box(7, 3.6, 10, 5.8, .6, hole); p.box(8, 14.6, 8, 5.6, .6, hole)
    out["console"] = p
    p = Pen(24); p.disc(12, 9.5, 7.5); p.poly([(5.6, 13.4), (18.4, 13.4), (12, 22.5)]); p.disc(12, 9.5, 3, hole); out["pin"] = p
    p = Pen(24); p.box(3, 4.5, 18, 17, 3); p.box(7, 2, 2.6, 5, 1.3); p.box(14.4, 2, 2.6, 5, 1.3); p.box(5.4, 10, 13.2, 9, 1, hole)
    p.disc(9, 13, 1.4); p.disc(15, 13, 1.4); p.disc(9, 16.8, 1.4); out["calendar"] = p
    p = Pen(24)
    for x, y in ((2, 2), (13.5, 2), (2, 13.5)):
        p.box(x, y, 8.5, 8.5, 1.6); p.box(x + 2.1, y + 2.1, 4.3, 4.3, .5, hole); p.box(x + 3, y + 3, 2.5, 2.5, .3)
    for x, y in ((13.5, 13.5), (18.8, 13.5), (16.1, 16.1), (13.5, 18.8), (18.8, 18.8)): p.box(x, y, 3.1, 3.1, .4)
    out["qr"] = p
    p = Pen(24); p.line([(6.2, 17.8), (16.6, 7.4)], 5); p.poly([(2.4, 21.6), (4, 15), (9, 20)]); p.line([(18.6, 5.4), (19, 5)], 5); out["pen"] = p
    p = Pen(24); p.disc(7, 18.4, 3.6); p.disc(17.6, 16, 3.6); p.line([(9.5, 18), (9.5, 5.6)], 2.3); p.line([(20.1, 15.6), (20.1, 3.4)], 2.3)
    p.poly([(8.4, 4.4), (21.2, 1.8), (21.2, 6.6), (8.4, 9.2)]); out["note"] = p
    p = Pen(24); p.disc(12, 12, 10.2); p.disc(12, 12, 8, hole)
    for r in (4.4,): p.d.ellipse([(12 - r - 1) * K, 2 * K, (12 + r + 1) * K, 22 * K], outline=WHITE, width=int(2 * K))
    p.box(3, 11, 18, 2, 0); p.box(11, 3, 2, 18, 0); out["globe"] = p
    p = Pen(24); p.box(2, 8.2, 6, 7.6, 1.2); p.poly([(6, 9), (12.6, 3.4), (12.6, 20.6), (6, 15)])
    p.arc(12.4, 12, 4.4, -48, 48, 2.1); p.arc(12.4, 12, 8.8, -48, 48, 2.1); out["sound"] = p
    p = Pen(24); p.disc(12, 9.2, 7.6); p.box(8, 12, 8, 4.6, .6); p.box(8, 17.6, 8, 2, 1); p.box(9.6, 20.4, 4.8, 2, 1); out["light"] = p
    p = Pen(48)
    for i in range(8):
        a = i * math.pi / 4
        p.disc(24 + 17 * math.sin(a), 24 - 17 * math.cos(a), 4.2, (255, 255, 255, 60 + 195 * i // 7))
    out["spin"] = p
    p = Pen(120, 80); p.cloud(2, 0, 116); out["puff"] = p  # the sky behind the cards
    for name, mood in (("buddy", 0), ("buddy2", 1), ("buddy3", 2)): out[name] = buddy(mood)
    for name, pen in out.items():
        pen.image().save(HERE / "ui" / f"{name}.png")
    for name, n in (("clock", 36), ("qr", 64)): # seen larger than the others
        (HERE / "ui" / str(n)).mkdir(exist_ok=True)
        out[name].im.resize((n, n), Image.BOX).save(HERE / "ui" / str(n) / f"{name}.png")


def small():
    """The icons at the size they are seen: the screen has 240 lines, and shrinking the large ones blurs them.
    Every edge falls on a whole pixel, and the strokes are 2 pixels wide."""
    hole, out = (255, 255, 255, 0), {}

    def new(n, name):
        out[n, name] = p = Pen(n)
        return p

    def arrow(p, x, top, bottom, reach, up):
        tip, k = (top, 1) if up else (bottom, -1)
        p.box(x - 1, top + .4, 2, bottom - top - .8, 1)
        p.line([(x - reach, tip + k * (reach + 1)), (x, tip + k * 1.2), (x + reach, tip + k * (reach + 1))], 2)

    def turn(p, c, r, w, size):  # two arrows chasing each other
        for t in (0, 180):
            p.arc(c, c, r, 200 + t, 318 + t, w)
            a = math.radians(330 + t); x, y = c + r * math.cos(a), c + r * math.sin(a)
            p.poly([(x + size * math.cos(a + b), y + size * math.sin(a + b)) for b in (math.pi / 2 + .15, math.pi + .5, .35)])

    p = new(16, "cloud"); p.disc(4, 9.5, 3.5); p.disc(8, 7, 4.5); p.disc(12.2, 9.2, 3.8); p.box(4, 8, 8.2, 5, 0)
    p = new(16, "check"); p.line([(3, 8.4), (6.4, 11.8), (13, 4.6)], 2.4)
    p = new(16, "warn"); p.box(7, 2, 2, 8, .8); p.box(7, 12, 2, 2, .8)
    p = new(16, "up"); arrow(p, 8, 2, 14, 4.6, True)
    p = new(16, "down"); arrow(p, 8, 2, 14, 4.6, False)
    p = new(16, "star"); star(p, 8, 8.6, 7.8)
    p = new(16, "clock"); p.disc(8, 8, 7); p.disc(8, 8, 5, hole); p.box(7, 4, 2, 5, .5); p.box(7, 7, 4, 2, .5)
    p = new(16, "gear")
    for i in range(8):
        a = i * math.pi / 4
        p.line([(8 + 4 * math.cos(a), 8 + 4 * math.sin(a)), (8 + 6.2 * math.cos(a), 8 + 6.1 * math.sin(a))], 2.7)
    p.disc(8, 8, 5.2); p.disc(8, 8, 2, hole)
    p = new(16, "sync"); turn(p, 8, 5.6, 2, 3.4)
    p = new(16, "undo"); p.arc(8.4, 9, 5, -90, 140, 2); p.poly([(8.6, .8), (8.6, 7.2), (3, 4)])
    p = new(16, "server")
    for y in (2, 9): p.box(1, y, 14, 5, 1.4); p.box(3, y + 2, 2, 1, 0, hole); p.box(8, y + 2, 5, 1, 0, hole)
    p = new(16, "link")
    p.d.arc([1 * K, 6 * K, 10 * K, 15 * K], 35, 250, fill=WHITE, width=2 * K); p.d.arc([6 * K, 1 * K, 15 * K, 10 * K], 215, 430, fill=WHITE, width=2 * K)
    p.line([(6, 10), (10, 6)], 2)
    p = new(16, "power"); p.arc(8, 8.8, 5.4, -48, 228, 2); p.box(7, 1, 2, 7, 1)
    p = new(16, "game"); p.box(0, 3, 16, 10, 5); p.box(2, 7, 6, 2, 0, hole); p.box(4, 5, 2, 6, 0, hole); p.box(12, 5, 2, 2, .7, hole); p.box(10, 9, 2, 2, .7, hole)
    p = new(16, "bell"); p.disc(8, 6.5, 4.5); p.box(3.5, 6.5, 9, 5, 0); p.box(2, 10, 12, 2, 1); p.box(7, 1, 2, 2, .8); p.box(6, 13, 4, 2, 1)
    p = new(16, "console"); p.box(2, 1, 12, 7, 1.4); p.box(4, 3, 8, 3, 0, hole); p.box(2, 9, 12, 6, 1.4); p.box(5, 11, 6, 2, 0, hole)
    p = new(16, "pin"); p.disc(8, 6, 5); p.poly([(3.6, 8.4), (12.4, 8.4), (8, 15.2)]); p.disc(8, 6, 2, hole)
    p = new(16, "calendar"); p.box(1, 3, 14, 12, 2); p.box(4, 1, 2, 4, .8); p.box(10, 1, 2, 4, .8); p.box(3, 7, 10, 6, 0, hole); p.box(5, 9, 2, 2, .5); p.box(9, 9, 2, 2, .5)
    p = new(16, "qr")
    for x, y in ((1, 1), (9, 1), (1, 9)): p.box(x, y, 6, 6, 1); p.box(x + 1, y + 1, 4, 4, 0, hole); p.box(x + 2, y + 2, 2, 2, 0)
    for x, y in ((9, 9), (13, 9), (11, 11), (9, 13), (13, 13)): p.box(x, y, 2, 2, 0)
    p = new(16, "pen"); p.line([(4.6, 11.4), (10.4, 5.6)], 3.2); p.poly([(1.2, 14.8), (2.4, 10.2), (5.8, 13.6)]); p.line([(12.4, 3.6), (12.6, 3.4)], 3.2)
    p = new(16, "note"); p.box(5, 3, 2, 9, 0); p.box(12, 2, 2, 8, 0); p.poly([(5, 2.6), (14, 1), (14, 4.2), (5, 5.8)]); p.disc(4.6, 12, 2.4); p.disc(11.6, 10.6, 2.4)
    p = new(16, "globe"); p.disc(8, 8, 7); p.disc(8, 8, 5, hole); p.box(2, 7, 12, 2, 0)
    p.d.ellipse([4.2 * K, 1 * K, 11.8 * K, 15 * K], outline=WHITE, width=int(1.7 * K))
    p = new(16, "sound"); p.box(1, 5, 4, 6, 1); p.poly([(3.6, 5.4), (8, 2), (8, 14), (3.6, 10.6)]); p.arc(8, 8, 3, -50, 50, 1.8); p.arc(8, 8, 6.2, -50, 50, 1.8)

    p = new(16, "light"); p.disc(8, 6, 5); p.box(5, 8, 6, 3, .5); p.box(5, 12, 6, 1, .4); p.box(6, 14, 4, 1, .4)
    # For the marks on the games and the facts on the top screen.
    p = new(12, "cloud"); p.disc(2.9, 7.1, 2.9); p.disc(6, 5.2, 3.4); p.disc(9.2, 7.2, 2.8); p.box(3, 6, 6.2, 4, 0)
    p = new(12, "check"); p.line([(2.4, 6.4), (4.8, 8.8), (9.6, 3.6)], 2)
    p = new(12, "warn"); p.box(5, 1, 2, 6, .8); p.box(5, 9, 2, 2, .8)
    p = new(12, "up"); arrow(p, 6, 1, 11, 3.4, True)
    p = new(12, "down"); arrow(p, 6, 1, 11, 3.4, False)
    p = new(12, "sync"); turn(p, 6, 4.1, 1.8, 2.7)
    p = new(12, "power"); p.arc(6, 6.6, 4, -46, 226, 1.8); p.box(5, 1, 2, 5, 1)
    # The console's buttons, for the texts: the ones in its font are blurred at this size. Each letter, 5x7 pixels.
    letters = {"A": "01110 11011 11011 11011 11111 11011 11011", "B": "11110 11011 11011 11110 11011 11011 11110",
               "X": "11011 11011 01110 00100 01110 11011 11011", "Y": "11011 11011 01110 01110 00100 00100 00100",
               "L": "11000 11000 11000 11000 11000 11000 11111", "R": "11110 11011 11011 11110 11100 11110 11011",
               "Z": "11111 00011 00110 01100 11000 11000 11111"}
    for name in ("A", "B", "X", "Y", "L", "R", "ZL", "ZR"):
        w = 13 if name in "ABXY" else 15 if len(name) == 1 else 19
        out[13, name.lower()] = p = Pen(w, 13)
        if w == 13: p.disc(6.5, 6.5, 6.5)
        else: p.box(0, 0, w, 13, 4)
        for i, c in enumerate(name):
            x0 = (w - 6 * len(name) + 1) // 2 + 6 * i
            for y, row in enumerate(letters[c].split()):
                for x, on in enumerate(row):
                    if on == "1": p.box(x0 + x, 3 + y, 1, 1, 0, hole)
    for n in (6, 16, 20, 26): out[n, "dot"] = p = Pen(n); p.disc(n / 2, n / 2, n / 2)
    for (n, name), p in out.items():
        (HERE / "ui" / str(n)).mkdir(exist_ok=True)
        p.im.resize(p.size, Image.BOX).save(HERE / "ui" / str(n) / f"{name}.png")


def buddy(mood):
    """The cloud of the icon with a face made from the logo's "u": two pause bars and a smile. Moods: happy, blinking, worried."""
    p = Pen(72, 50)
    edge, ink, leaf = (92, 172, 232, 255), (24, 84, 160, 255), (104, 182, 48, 255)
    p.cloud(1.5, 1, 69, edge); p.cloud(1.5, 1.8, 69, edge)
    p.cloud(4.2, 2.8, 63.6, (206, 229, 248, 255)); p.cloud(4.2, 2.8, 62.4, WHITE)
    for x in (30.5, 41.5):
        if mood == 1: p.box(x - 3.2, 23.4, 6.4, 2.6, 1.3, ink)
        else: p.box(x - 2.3, 17.4 + mood, 4.6, 11 - mood, 2.1, ink)
    for x in (22.5, 49.5): p.disc(x, 30.5, 3, (255, 190, 178, 255))
    if mood == 2: p.arc(36, 39.4, 5, 215, 325, 2.6, (214, 126, 24, 255))
    else: p.arc(36, 28.6, 6.6, 30, 150, 2.8, leaf)
    return p


def icon():
    """In the style of the system's own: a gradient with a light inner edge, and a figure with some volume."""
    n = 48 * K

    def mask(draw):
        m = Image.new("L", (n, n), 0); draw(ImageDraw.Draw(m)); return m

    def grad(*stops):  # (height from 0 to 1, colour)
        at = [s[0] for s in stops]
        row = lambda y: tuple(round(lerp(at, [s[1][c] for s in stops], y / n)) for c in range(3))
        im = Image.new("RGB", (1, n)); im.putdata([row(y) for y in range(n)]); return im.resize((n, n))

    def lerp(xs, ys, x):
        for x0, x1, y0, y1 in zip(xs, xs[1:], ys, ys[1:]):
            if x <= x1: return y0 + (y1 - y0) * max(0, x - x0) / (x1 - x0)
        return ys[-1]

    def put(what, m, amount=1.0):
        what = what if isinstance(what, Image.Image) else Image.new("RGB", (n, n), what)
        im.paste(what, (0, 0), m.point(lambda v: int(v * amount)))

    def disc(d, x, y, r): d.ellipse([(x - r) * K, (y - r) * K, (x + r) * K, (y + r) * K], fill=255)

    def cloud(d, x, y, s):
        disc(d, x + .23 * s, y + .43 * s, .20 * s); disc(d, x + .50 * s, y + .30 * s, .28 * s); disc(d, x + .78 * s, y + .42 * s, .21 * s)
        d.rectangle([(x + .23 * s) * K, (y + .36 * s) * K, (x + .78 * s) * K, (y + .63 * s) * K], fill=255)

    def arrow(x, up, y=18.4, h=14.2, w=2.3, head=5.4, tall=6.2):
        k, tip, end = (1, y, y + h) if up else (-1, y + h, y)
        m = mask(lambda d: d.polygon([(a * K, b * K) for a, b in ((x, tip), (x + head, tip + k * tall), (x + w, tip + k * tall), (x + w, end),
                                                                  (x - w, end), (x - w, tip + k * tall), (x - head, tip + k * tall))], fill=255))
        return m.filter(ImageFilter.GaussianBlur(.35 * K)).point(lambda v: max(0, min(255, (v - 128) * 6 + 128)))  # rounded corners

    im, dark = grad((0, (122, 205, 248)), (.5, (52, 150, 226)), (1, (24, 98, 190))), (8, 50, 120)
    put((20, 84, 168), ImageChops.invert(mask(lambda d: d.rounded_rectangle([1.1 * K, 1.1 * K, n - 1.1 * K, n - 1.1 * K], 2.2 * K, fill=255))), .9)
    m = mask(lambda d: cloud(d, 3.6, 10.2, 40.8))
    put(dark, ImageChops.offset(m, 0, int(1.3 * K)).filter(ImageFilter.GaussianBlur(1.1 * K)), .55)
    put(grad((0, WHITE), (.57, WHITE), (1, (214, 232, 248))), m)
    put(dark, ImageChops.subtract(m, ImageChops.offset(m, 0, int(-.8 * K))), .28)  # its lower edge, in shadow
    put(grad((.38, (60, 160, 235)), (.72, (22, 96, 190))), arrow(18.6, True))
    put(grad((.38, (140, 200, 60)), (.72, (70, 160, 40))), arrow(29.4, False))
    im.resize((48, 48), Image.LANCZOS).save(HERE / "icon.png")
    im.resize((512, 512), Image.LANCZOS).save(HERE / "icon-512.png")  # for GitHub


def sound():
    rate, notes = 22050, ((0.0, 659.26), (0.14, 987.77))
    pcm = []
    for n in range(int(rate * 1.1)):
        t = n / rate
        v = sum(math.sin(math.tau * f * (t - s)) * math.exp(-5 * (t - s)) * min(1, (t - s) * 200) for s, f in notes if t >= s)
        pcm.append(int(v * 7000 * min(1, (1.1 - t) * 20)))
    with wave.open(str(HERE / "banner.wav"), "wb") as w:
        w.setparams((2, 2, rate, 0, "NONE", ""))
        w.writeframes(b"".join(struct.pack("<hh", v, v) for v in pcm))


ui(); small(); icon(); sound()
