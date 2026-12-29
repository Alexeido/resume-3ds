"""The QR code shown on the web, read by the same reader the app has. Usage: test_qr.py build/qr_read"""
import random, subprocess, sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "server"))
import qr

W, H = 400, 240
rnd = random.Random(3)
texts = ["savesync:" + "".join(rnd.choice("abcdefghijklmnopqrstuvwxyz0123456789-.") for _ in range(n)) + "#ABCDEFGHJK23"
         for n in range(1, 192, 4)]


def frame(m):
    """What the camera would see: the code centred, slightly rotated, on a noisy grey background."""
    n = len(m) + 8
    real = len(m) <= 41  # a server name can't get any longer; the largest ones, without noise
    k, tilt = (210 / n, rnd.uniform(-.08, .08)) if real else (max(1, 240 // n), 0)
    noise = 18 if real else 0
    out = bytearray()
    for y in range(H):
        for x in range(W):
            dx, dy = x - W / 2, y - H / 2
            u, v = int((dx - dy * tilt) / k + n / 2) - 4, int((dy + dx * tilt) / k + n / 2) - 4
            if -4 <= u < n - 4 and -4 <= v < n - 4:
                c = 55 if 0 <= u < len(m) and 0 <= v < len(m) and m[v][u] else 205
            else:
                c = 110
            out.append(max(0, min(255, c + rnd.randint(-noise, noise))))
    return bytes(out)


codes = [qr.matrix(t) for t in texts]
sizes = [len(m) for m in codes]
TRIES = 3  # the camera gives many frames: reading it in one is enough, and never wrongly
got = subprocess.run([sys.argv[1]], input=b"".join(frame(m) for m in codes for _ in range(TRIES)),
                     capture_output=True, check=True).stdout.decode("latin1").split("\n")[:-1]
assert len(got) == len(texts) * TRIES
for i, t in enumerate(texts):
    seen = set(got[i * TRIES:(i + 1) * TRIES]) - {"-"}
    assert seen == {t}, (sizes[i], t, seen)
assert len(set(sizes)) == 9, sorted(set(sizes))  # from version 2 to 10
print(f"qr: OK ({len(texts)} codes, from {min(sizes)} to {max(sizes)} modules)")
