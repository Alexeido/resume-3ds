"""app/art/sounds/*.wav: the sounds of the buttons, made from nothing (numpy): a small FM electric piano with a bit of
room, as in the console menus of that time. Two or more notes always sound as one gesture, never as a little tune, and
they are of C major, the key of the two songs."""
import wave
from pathlib import Path
import numpy as np

RATE = 32000
OUT = Path(__file__).parent / "sounds"
rng = np.random.default_rng(5)


def eq(x, low, high):
    n = len(x) + 2048
    f = np.fft.rfftfreq(n, 1 / RATE)
    g = f ** 2 / (f ** 2 + low ** 2) / np.sqrt(1 + (f / high) ** 6)
    return np.fft.irfft(np.fft.rfft(x, n, axis=0) * g[:, None], axis=0)[:len(x)]


def note(midi, ms, hard=.5, pan=0., mute=False):
    """One key. hard: how strongly it is pressed, which is what makes it bright; pan: from -1 to 1."""
    t = np.arange(int(ms * RATE / 1000 * 1.6)) / RATE
    fall = ms / 1000 * (.16 if mute else .42)
    sides = []
    for s in (-1, 1):  # each side slightly out of tune with the other
        ph = 2 * np.pi * 440 * 2 ** ((midi - 69) / 12) * 2 ** (s * 3.5 / 1200) * t
        tine = np.sin(ph * 14.02) * np.exp(-t / .011) * .55 * hard
        body = np.sin(ph) * (1.5 * hard * np.exp(-t / (fall * .4)) + .18)
        second = np.sin(ph * 2 + .6 * np.sin(ph * 3) * np.exp(-t / .05)) * np.exp(-t / (fall * .45))
        sides.append((np.sin(ph + body + tine) * np.exp(-t / fall) + .32 * second) * (1 + s * pan))
    x = np.stack(sides, 1)
    n = int(.0012 * RATE)
    x[:n] *= np.linspace(0, 1, n)[:, None]; x[-300:] *= np.linspace(1, 0, 300)[:, None]
    return x


def room(x, ms, wet):
    n = int(ms * RATE / 1000)
    ir = rng.standard_normal((n, 2)) * np.exp(-np.arange(n) / n * 5)[:, None]
    ir[:int(.006 * RATE)] = 0
    ir = eq(ir, 350, 5200)
    ir /= np.sqrt((ir ** 2).sum(0))
    y = np.concatenate([x, np.zeros((n - 1, 2))])
    return y + wet * np.stack([np.convolve(x[:, c], ir[:, c]) for c in (0, 1)], 1)


def save(name, level, *parts, wet=.3, ms=260, high=7500):  # parts: (when in ms, how loud, note)
    x = np.zeros((max(int(t * RATE / 1000) + len(p) for t, _, p in parts), 2))
    for t, v, p in parts: x[int(t * RATE / 1000):][:len(p)] += v * p
    x = eq(room(x, ms, wet), 200, high)
    x = np.round(x * 400) / 400  # a little grain, as if it came out of a small memory
    x = np.tanh(x * 1.1 * level / np.sqrt(np.convolve((x ** 2).mean(1), np.ones(640) / 640).max())) / 1.1
    x = x[:len(x) - int(np.argmax(np.abs(x[::-1]).max(1) > .0025))]
    n = min(1600, len(x) // 4)
    x[-n:] *= np.linspace(1, 0, n)[:, None]
    with wave.open(str(OUT / f"{name}.wav"), "wb") as w:
        w.setparams((2, 2, RATE, 0, "NONE", "")); w.writeframes((x * 32767).astype("<i2").tobytes())


for i, hard in enumerate((.6, .45, .7, .52), 1):  # never quite the same twice
    save(f"move{i}", .075, (0, 1, note(76, 42, hard, mute=True)), wet=.14, ms=110, high=5200)
save("open", .14, (0, 1, note(71, 190, .55, -.2)), (3, .8, note(76, 190, .6, .2)))
save("back", .115, (0, 1, note(67, 120, .3, -.2)), (4, .7, note(71, 120, .3, .2)), high=3800)
save("tab1", .115, (0, 1, note(79, 90, .75)), (0, .5, note(74, 90)))
save("tab2", .115, (0, 1, note(76, 90, .75)), (0, .5, note(72, 90)))
save("on", .13, (0, 1, note(79, 150, .9)), (0, .6, note(72, 150, .4)))
save("off", .115, (0, 1, note(72, 90, .25)), (0, .6, note(67, 90, .2)), high=3000, wet=.18)
save("ask", .14, (0, .8, note(69, 420, .45, -.3)), (9, .8, note(74, 420, .5, .3)), (16, .6, note(76, 420)), ms=420, wet=.4)
save("sync", .11, *((i * 11, .7, note(n, 420, .4, pan)) for i, (n, pan) in enumerate(((65, -.4), (72, .4), (76, -.2)))), ms=420, wet=.5, high=4800)
save("done", .15, *((i * 13, .75, note(n, 620, .6, pan)) for i, (n, pan) in enumerate(((60, -.4), (67, .4), (74, -.2), (76, .2)))), ms=520, wet=.45)
save("warn", .13, (0, 1, note(69, 130, .4)), (0, .7, note(71, 130, .4)), high=4500)
save("bad", .15, (0, 1, note(60, 170, .9, mute=True)), (0, .9, note(61, 170, .8, mute=True)), (0, .8, note(66, 170, mute=True)), high=3000, wet=.2)
assert sum(f.stat().st_size + 32 for f in OUT.glob("*.wav")) <= 700 * 1024, "POOL in app/source/sound.c"
