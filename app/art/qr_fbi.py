"""docs/qr-fbi.png: the QR code FBI scans to install the latest version (Pillow)."""
import re, sys
from pathlib import Path
from PIL import Image

root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "server"))
import qr

repo = re.search(r"^REPO\s*:=\s*(\S+)", (root / "Makefile").read_text(), re.M)[1]
m = qr.matrix(f"https://github.com/{repo}/releases/latest/download/Resume.cia")
n = len(m) + 8  # the quiet zone the standard asks for
im = Image.new("L", (n, n), 255)
for y, row in enumerate(m):
    for x, on in enumerate(row):
        im.putpixel((x + 4, y + 4), 0 if on else 255)
im.resize((n * 10, n * 10), Image.NEAREST).save(root / "docs/qr-fbi.png", optimize=True)
