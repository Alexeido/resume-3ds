"""Dibuja el icono, el banner, su sonido y los iconos de la app. Necesita Pillow.
Los resultados estan guardados en esta carpeta: solo hay que ejecutarlo si se cambia algo."""
import math, struct, wave
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

HERE = Path(__file__).resolve().parent
K = 16  # se dibuja 16 veces mas grande y se reduce, para que los bordes queden suaves
BLUE, DEEP, WHITE = (11, 116, 196, 255), (7, 78, 140, 255), (255, 255, 255, 255)


class Pen:
    """Coordenadas en pixeles finales."""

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

    def cloud(self, x, y, s, c=WHITE):  # s = ancho
        self.disc(x + .24 * s, y + .44 * s, .19 * s, c)
        self.disc(x + .50 * s, y + .30 * s, .27 * s, c)
        self.disc(x + .78 * s, y + .42 * s, .21 * s, c)
        self.box(x + .24 * s, y + .33 * s, .54 * s, .30 * s, .05 * s, c)

    def arrow(self, x, y, h, up, w, c=WHITE):
        """Flecha vertical centrada en x que empieza en y y mide h."""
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
    p = Pen(48)
    for i in range(8):
        a = i * math.pi / 4
        p.disc(24 + 17 * math.sin(a), 24 - 17 * math.cos(a), 4.2, (255, 255, 255, 60 + 195 * i // 7))
    out["spin"] = p
    for name, pen in out.items():
        pen.image().save(HERE / "ui" / f"{name}.png")


def emblem(p, x, y, s):
    """Nube blanca con una flecha que sube y otra que baja."""
    p.cloud(x, y, s)
    p.arrow(x + .37 * s, y + .22 * s, .30 * s, True, .062 * s, BLUE)
    p.arrow(x + .65 * s, y + .22 * s, .30 * s, False, .062 * s, DEEP)


def icon():
    p = Pen(48, bg=BLUE)
    p.d.rectangle([0, 30 * K, 48 * K, 48 * K], fill=DEEP)
    p.d.ellipse([-14 * K, 18 * K, 62 * K, 44 * K], fill=BLUE)
    emblem(p, 4, 8, 40)
    p.image().convert("RGB").save(HERE / "icon.png")


def banner():  # la imagen plana de antes: ahora se usa el modelo de banner3d.py
    p = Pen(256, 128)
    p.box(8, 14, 240, 100, 22, BLUE)
    emblem(p, 20, 34, 86)
    f = next(f for f in ("NotoSans-Bold.ttf", "Ubuntu-B.ttf", "DejaVuSans-Bold.ttf") if try_font(f))
    font = ImageFont.truetype(f, 35 * K)
    p.d.text((118 * K, 62 * K), "Save", font=font, fill=WHITE, anchor="ls")
    p.d.text((118 * K, 97 * K), "Sync", font=font, fill=WHITE, anchor="ls")
    p.image().save(HERE / "banner.png")


def try_font(name):
    try:
        return ImageFont.truetype(name, 10)
    except OSError:
        return None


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


ui(); icon(); banner(); sound()
