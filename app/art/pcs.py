"""The pictures of the PCs, for the app. Needs Pillow, numpy and librsvg (python3-gi, gir1.2-rsvg-2.0).

A PC is put together from its parts (pc/src/pcart.rs, which this file copies: a change there goes here too), and there
are thousands of combinations. So the console draws it in layers: the computer with its lights left out, the lights,
in white so that they can be tinted (or the rainbow ones), and the system's logo. The three together give the same
picture, pixel by pixel. Output: app/art/pcs/*.png and app/source/pcs.h. The results are stored: only run it when
something changes. With a file name, it leaves a sheet there to look at."""
import json, sys
from pathlib import Path
import gi, numpy as np
gi.require_version("Rsvg", "2.0")
from gi.repository import Rsvg
from PIL import Image

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
SYSTEMS = json.loads((ROOT / "pc/art/os.json").read_text())
FORMS = ["tower", "laptop", "mini", "aio", "deck", "cube", "window"]  # the last one: a tower with its glass side
COLORS = ["white", "gray", "black"]
LIGHTS = {"0": "", "r": "#FF3B45", "o": "#FF8A1F", "y": "#FFD21F", "g": "#3DE06B", "c": "#22E0E8", "b": "#2F7DFF", "p": "#A64DFF", "k": "#FF5CC0", "x": "url(#rb)"}
KEYS = ["#FF3B45", "#FF8A1F", "#FFD21F", "#3DE06B", "#22E0E8", "#2F7DFF", "#A64DFF"]
SIZE, LOGO = 48, 16
MAIN = [("#F4F6F9", "#DCE2E9", "#B9C3CE", "#9AA6B3"), ("#98A2AE", "#7F8A97", "#626D7A", "#515B67"), ("#2B313A", "#1E232A", "#0F1216", "#4A535F")]


def pc(form, color, lit, art=""):
    """The SVG, and where the logo goes: x, y, size."""
    main, shade, edge, detail = MAIN[color]
    on, at = bool(lit), []
    s = ['<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 96 96"><defs><linearGradient id="sc" x1="0" y1="0" x2="1" y2="1"><stop offset="0" stop-color="#24324A"/><stop offset="1" stop-color="#0E1523"/></linearGradient>'
         '<linearGradient id="rb" x1="0" y1="0" x2="1" y2="1"><stop offset="0" stop-color="#FF3B45"/><stop offset=".25" stop-color="#FFB81F"/><stop offset=".5" stop-color="#3DE06B"/><stop offset=".75" stop-color="#2F9DFF"/><stop offset="1" stop-color="#B44DFF"/></linearGradient></defs>']
    add = s.append
    def r(x, y, w, h, rx, fill, more=""): add(f'<rect x="{x}" y="{y}" width="{w}" height="{h}" rx="{rx}" fill="{fill}"{more}/>')
    def c(x, y, rad, fill, more=""): add(f'<circle cx="{x}" cy="{y}" r="{rad}" fill="{fill}"{more}/>')
    def p(d, fill, more=""): add(f'<path d="{d}" fill="{fill}"{more}/>')
    def ring(x, y, rad, w): add(f'<circle cx="{x}" cy="{y}" r="{rad}" fill="none" stroke="{lit}" stroke-width="{w}"/>')
    def shadow(x, w): add(f'<ellipse cx="{x + w / 2}" cy="88" rx="{w / 2}" ry="2.6" fill="#0B2A4A" opacity=".16"/>')
    def logo(x, y, size):
        at.extend((x, y, size))
        add(f'<g transform="translate({x} {y}) scale({size / 24})">{art}</g>')
    def glow(x, y, w, h, rx):
        for i in 1, 2, 3:
            g = i * 1.3
            if on: r(x - g, y - g, w + 2 * g, h + 2 * g, rx + g, lit, ' opacity=".14"')
    def screen(x, y, w, h, size):
        r(x, y, w, h, 1.6, "url(#sc)")
        p(f"M{x + w * .55} {y}h{w * .25}l{-w * .3} {h}h{-w * .25}z", "#FFFFFF", ' opacity=".05"')
        logo(x + (w - size) / 2, y + (h - size) / 2, size)
    def monitor(x, y, w, h, size):
        r(x + w / 2 - 4, y + h - 1, 8, 87 - y - h, 0, shade); r(x + w / 2 - 12, 85, 24, 3, 1.5, edge)
        r(x, y, w, h, 3.2, edge); r(x, y, w, h - 1.2, 3.2, main); screen(x + 2.6, y + 2.6, w - 5.2, h - 7.4, size)

    if form in ("tower", "window"):
        shadow(4, 88); monitor(4, 26, 52, 40, 24)
        x, y, w, h = 60, 14, 32, 74
        glow(x, y, w, h, 3.5)
        r(x, y, w, h, 3.5, edge); r(x, y, w, h - 1.6, 3.5, main); r(x, y, 3, h - 1.6, 1.5, shade)
        if form == "window":
            r(x + 5, y + 6, w - 8, 52, 2.2, "#0C1017"); r(x + 7, y + 40, w - 12, 5, 1, "#323B48")
            for i in 0, 1:
                fx, fy = x + w / 2 + 1, y + 16 + i * 16
                if on: c(fx, fy, 8, lit, ' opacity=".22"')
                c(fx, fy, 6.6, "#1B222D")
                if on: ring(fx, fy, 6.2, 1.6)
                else: c(fx, fy, 5.6, "#2A3340")
                c(fx, fy, 1.7, lit if on else "#4B5666")
                for a in 0, 120, 240: p(f"M{fx} {fy}q3.6 -1.4 4.2 -3.8", "none", f' stroke="#8FA0B5" stroke-width="1.2" opacity=".55" transform="rotate({a} {fx} {fy})"')
            if on: r(x + 7, y + 49, w - 12, 1.6, .8, lit)
            p(f"M{x + 20} {y + 6}h8l-16 52h-8z", "#FFFFFF", ' opacity=".06"')
        else:
            r(x + 7, y + 7, w - 11, 4, 1.2, shade); r(x + 7, y + 14, w - 11, 4, 1.2, shade)
            for i in range(5): r(x + 9, y + 26 + i * 5, w - 15, 1.8, .9, shade)
            if on: r(x + 1, y + 3, 1.8, h - 8, .9, lit)
        c(x + w / 2 + 1, y + 65.5, 2.6, detail); c(x + w / 2 + 1, y + 65.5, 1.3, lit if on else shade)
    elif form == "laptop":
        shadow(6, 84); glow(12, 64, 72, 16, 3)
        r(14, 18, 68, 48, 3.6, edge); r(14, 18, 68, 47, 3.6, main); screen(16.8, 20.8, 62.4, 40, 27)
        p("M12 66h72l7 17a2.6 2.6 0 0 1 -2.5 3.6h-81a2.6 2.6 0 0 1 -2.5 -3.6z", edge); p("M12 65h72l7 16.6a2.4 2.4 0 0 1 -2.4 3.2h-81.2a2.4 2.4 0 0 1 -2.4 -3.2z", main)
        p("M15.5 67.4h65l2.8 7.2h-70.6z", "#12171F")
        for row in range(3):
            y, x0, x1 = 68.4 + row * 2.1, 16.6 - row * .9, 79.4 + row * .9
            step = (x1 - x0) / 13
            for k in range(13): r(x0 + k * step + .4, y, step - .8, 1.4, .4, (KEYS[k * 7 // 13] if lit == LIGHTS["x"] else lit) if on else "#5B6675")
        r(39, 76.6, 18, 6, 1.2, shade)
    elif form == "mini":
        shadow(4, 88); monitor(4, 24, 56, 42, 26); glow(64, 68, 28, 20, 4)
        r(64, 68, 28, 20, 4, edge); r(64, 68, 28, 18.6, 4, main); r(68, 73, 9, 1.8, .9, detail); r(68, 77, 5, 1.8, .9, detail); c(86, 76, 2, lit if on else detail)
        if on: r(67, 83, 22, 1.4, .7, lit)
    elif form == "aio":
        shadow(20, 56); glow(6, 12, 84, 60, 5)
        r(38, 70, 20, 15, 0, shade); r(28, 84, 40, 4, 2, edge); r(6, 12, 84, 60, 5, edge); r(6, 12, 84, 58.6, 5, main); screen(9.4, 15.4, 77.2, 44, 30)
        r(44, 64, 8, 1.8, .9, lit if on else detail)
    elif form == "deck":
        glow(3, 27, 90, 42, 15)
        p("M17 26h62c9 0 15 6 15 15v14c0 9 -3 17 -10 17c-5 0 -7 -4 -12 -4h-48c-5 0 -7 4 -12 4c-7 0 -10 -8 -10 -17v-14c0 -9 6 -15 15 -15z", edge)
        p("M17 25h62c9 0 15 6 15 15v14c0 9 -3 16.6 -10 16.6c-5 0 -7 -4 -12 -4h-48c-5 0 -7 4 -12 4c-7 0 -10 -7.6 -10 -16.6v-14c0 -9 6 -15 15 -15z", main)
        r(22, 28.6, 52, 34.6, 2.6, "#0A0D12"); screen(23.8, 30.4, 48.4, 31, 22)
        for x in 13, 83:
            if on: c(x, 37, 7.4, lit, ' opacity=".25"'); ring(x, 37, 5.6, 1.5)
            c(x, 37, 4.8, edge); c(x, 36.6, 3.5, detail); r(x - 4.4, 54, 8.8, 8.8, 1.8, shade)
        r(9.4, 46.6, 7.2, 2.4, .8, detail); r(11.8, 44.2, 2.4, 7.2, .8, detail)
        for dx, dy in (0, -3), (3, 0), (0, 3), (-3, 0): c(83 + dx, 47.8 + dy, 1.35, detail)
    else:
        shadow(8, 80); glow(14, 18, 56, 56, 7)
        r(14, 18, 56, 58, 7, edge); r(14, 18, 56, 56.4, 7, main); r(18, 22, 48, 42, 4, "url(#sc)"); logo(28, 29, 28)
        r(20, 68, 44, 2.4, 1.2, lit if on else detail); r(20, 76, 8, 3, 1, edge); r(56, 76, 8, 3, 1, edge)
        for top, fill in (72, edge), (71, shade):
            p(f"M58 {top}h24c6 0 9 6 9.6 11.5c.3 3.5 -1.2 5 -3.4 5c-3 0 -4.4 -4 -7.2 -4h-22c-2.8 0 -4.2 4 -7.2 4c-2.2 0 -3.7 -1.5 -3.4 -5c.6 -5.5 3.6 -11.5 9.6 -11.5z", fill)
        r(54.6, 76.2, 6.4, 2, .7, detail); r(56.8, 74, 2, 6.4, .7, detail); c(64.6, 81, 2, detail); c(75.4, 81, 2, detail)
        c(82, 74.8, 1.2, lit if on else detail); c(82, 79.4, 1.2, detail); c(84.3, 77.1, 1.2, detail); c(79.7, 77.1, 1.2, detail)
    return "".join(s) + "</svg>", at


def render(svg, size, k=8):
    """RGBA from 0 to 1, with the color already multiplied by the alpha."""
    n = size * k
    pix = Rsvg.Handle.new_from_data(svg.replace("<svg ", f'<svg width="{n}" height="{n}" ', 1).encode()).get_pixbuf()
    a = np.frombuffer(pix.get_pixels(), np.uint8).reshape(n, n, 4).astype(float) / 255
    a[..., :3] *= a[..., 3:]
    return a.reshape(size, k, size, k, 4).mean((1, 3))


def image(p):
    """To a normal image. What can't be seen takes the color of what is next to it, or its edge darkens when shrunk."""
    a = p[..., 3]
    rgb, known = np.where(a[..., None] > 1e-3, p[..., :3] / np.maximum(a, 1e-3)[..., None], 0), a > 1e-3
    for _ in range(4):
        total, n = np.zeros_like(rgb), np.zeros_like(a)
        for d in (1, 0), (-1, 0), (0, 1), (0, -1):
            total += np.roll(rgb * known[..., None], d, (0, 1)); n += np.roll(known, d, (0, 1))
        rgb = np.where(known[..., None], rgb, total / np.maximum(n, 1)[..., None]); known |= n > 0
    return Image.fromarray((np.dstack([rgb, a]).clip(0, 1) * 255).round().astype(np.uint8))


def layers(form, color):
    """The computer without its lights, how much light there is in each pixel, and the rainbow's. The picture is linear
    in the color of the lights, so two of them are enough to know."""
    dark, bright, rainbow = (render(pc(form, color, c)[0], SIZE) for c in ("#000000", "#FFFFFF", LIGHTS["x"]))
    b = (bright - dark)[..., :3].mean(2).clip(0, 1)
    under = np.dstack([dark[..., :3], (dark[..., 3] - b).clip(0, 1)]) / np.maximum(1 - b, .02)[..., None]
    return under, np.dstack([b] * 4), np.dstack([(rainbow - dark)[..., :3].clip(0, 1), b])


def main():
    out = HERE / "pcs"
    for f in out.glob("*.png"): f.unlink()
    all_ = []
    for form in FORMS:
        for color in range(3):
            all_ += [render(pc(form, color, "")[0], SIZE), layers(form, color)[0]]
    all_ += [layers(f, 1)[1] for f in FORMS] + [layers(f, 1)[2] for f in FORMS]
    for o in SYSTEMS: all_.append(render(f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24">{o["art"]}</svg>', LOGO))
    for i, p in enumerate(all_): image(p).save(out / f"{i:03}.png", optimize=True)
    q = lambda l: ", ".join(f'"{x}"' for x in l)
    logos = ", ".join("{%s}" % ", ".join(f"{v / 2:g}f" if v / 2 % 1 else f"{v / 2:g}" for v in pc(f, 0, "")[1]) for f in FORMS)
    colors = ", ".join("0x" + (LIGHTS[k][1:] if LIGHTS[k][:1] == "#" else "000000") for k in LIGHTS)
    (ROOT / "app/source/pcs.h").write_text(f"""// Generated by app/art/pcs.py. The layers a PC is drawn with, in the order of pcs.t3x: for each shape and color, the
// computer turned off and with its lights left out; the lights of each shape; the rainbow ones; the logos.
#pragma once
#define PC_FORMS {len(FORMS)}
#define PC_SYSTEMS {len(SYSTEMS)}
enum {{ PC_LIGHT = PC_FORMS * 3 * 2, PC_RAINBOW = PC_LIGHT + PC_FORMS, PC_LOGO = PC_RAINBOW + PC_FORMS, PC_COUNT = PC_LOGO + PC_SYSTEMS }};
static const char *const g_pcForms[PC_FORMS] = {{{q(FORMS)}}}; // "window": a tower with its glass side
static const char *const g_pcColors[3] = {{{q(COLORS)}}};
static const char g_pcLights[] = "{''.join(LIGHTS)}"; // the first one, off; the last one, rainbow
static const unsigned g_pcTints[] = {{{colors}}};
static const char *const g_pcSystems[PC_SYSTEMS] = {{{q(o["key"] for o in SYSTEMS)}}};
static const float g_pcLogos[PC_FORMS][3] = {{{logos}}}; // x, y and size, in a picture of {SIZE}
""")
    # The three layers together have to give the whole picture.
    over = lambda top, under: top + under * (1 - top[..., 3:])
    worst = 0
    for f in FORMS:
        for color in range(3):
            under, light, rb = layers(f, color)
            for k, lit in LIGHTS.items():
                if not lit: continue
                tint = [int(lit[i:i + 2], 16) / 255 for i in (1, 3, 5)] + [1] if k != "x" else None
                worst = max(worst, abs(over(light * tint if tint else rb, under) - render(pc(f, color, lit)[0], SIZE)).max())
    print(len(all_), "images; the biggest difference with the whole picture:", round(worst * 255, 1), "of 255")
    if len(sys.argv) > 1:
        im = Image.new("RGBA", (12 * 100, 7 * 100), "#EAF3FB")
        for i in range(84):
            f, k = FORMS[i // 12], list(LIGHTS)[(i * 7 + i // 12) % 10]
            p = render(pc(f, i % 3, LIGHTS[k], SYSTEMS[i % len(SYSTEMS)]["art"])[0], 96)
            im.alpha_composite(image(p), (i % 12 * 100 + 2, i // 12 * 100 + 2))
        im.save(sys.argv[1])


if __name__ == "__main__":
    main()
