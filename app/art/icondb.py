"""Which games have an icon in 3dsdb (https://github.com/ghost-land/3dsdb), so as not to ask for each one.

    git clone --filter=blob:none --no-checkout --depth 1 https://github.com/ghost-land/3dsdb.git DIR
    icondb.py list DIR > app/icondb.txt    # to bring the list up to date
    icondb.py build OUT.bin                # what goes in the app (make does it)

The list holds the commit it was made from, and the icons are asked for at that commit: whatever happens
there later, they are still these.
"""
import re, struct, subprocess, sys
from pathlib import Path

LIST = Path(__file__).parents[1] / "icondb.txt"
# The order is that of KINDS in app/source/icondb.c. "extras" is left out: homebrew may share its Title ID with others.
KINDS = ["base", "digital-demos", "kiosk-demos", "region-free", "unknown-other", "videos", "virtual-console"]


def make(folder):
    git = lambda *a: subprocess.run(["git", "-C", folder, *a], capture_output=True, text=True, check=True).stdout
    found = {k: [] for k in KINDS}
    for path in git("ls-tree", "-r", "--name-only", "HEAD").split("\n"):
        m = re.fullmatch(r"db/3ds/([a-z-]+)/00040000([0-9A-F]{6})00/icon\.jpg", path)
        if m and m[1] in found:
            found[m[1]].append(m[2])
    print(git("rev-parse", "HEAD").strip())
    for k in KINDS:
        print(k, *sorted(found[k]))


def build(out):
    commit, *lines = LIST.read_text().split("\n")
    assert re.fullmatch("[0-9a-f]{40}", commit)
    games = {}
    for line in filter(None, lines):
        kind, *ids = line.split(" ")
        for i in ids:
            games[int(i, 16)] = KINDS.index(kind)
    Path(out).write_bytes(commit.encode() + b"".join(struct.pack("<I", i << 8 | k) for i, k in sorted(games.items())))


if __name__ == "__main__":
    {"list": make, "build": build}[sys.argv[1]](sys.argv[2])
