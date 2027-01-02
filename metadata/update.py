"""Tells everybody's Resume that there is a new version: fills in the files of this folder from a release that is
already published. Usage: python3 metadata/update.py TAG, and then commit them to main.
It downloads what people will download, so nothing is offered that isn't there. What hasn't changed stays as it was."""
import hashlib, json, re, sys, urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent
read = lambda path, what: re.search(what, (HERE.parent / path).read_text(), re.M)[1]
REPO, CONSOLE, PC = read("Makefile", r"^REPO\s*:= (\S+)"), read("Makefile", r"^VERSION\s*:= (\S+)"), read("pc/Cargo.toml", r'^version = "(.+)"')
FILES = {"3ds": (CONSOLE, ["Resume.cia", "Resume.3dsx"]), "windows": (PC, [f"resume-{PC}-windows-x86_64.zip"]), "linux": (PC, [f"resume-{PC}-linux-x86_64.tar.gz"])}


def get(url):
    with urllib.request.urlopen(urllib.request.Request(url, headers={"User-Agent": "Resume"}), timeout=60) as r:
        return r.read()


def main(tag):
    release = json.loads(get(f"https://api.github.com/repos/{REPO}/releases/tags/{tag}"))
    there = {a["name"]: a for a in release["assets"]}
    for name, (version, files) in FILES.items():
        if not all(f in there for f in files):
            print(f"{name}: {tag} doesn't have {' and '.join(files)}, left as it was")
            continue
        hashes = ""
        for f in files:
            data = get(there[f]["browser_download_url"])
            h = hashlib.sha256(data).hexdigest()
            assert there[f].get("digest") in (None, f"sha256:{h}"), f"{f} didn't arrive well"
            # With the wrong number, the consoles would offer the same one forever.
            assert not f.endswith(".3dsx") or version.encode() in data, f"{f} isn't {version}"
            hashes += f"{h}  {f}\n"
        out = HERE / f"{name}.txt"
        if out.exists() and out.read_text().endswith("\n" + hashes):
            print(f"{name}: hasn't changed")
            continue
        out.write_text(f"version {version}\nrelease {tag}\n{hashes}")
        print(f"{name}: {version}, in {tag}")


if __name__ == "__main__":
    main(sys.argv[1]) if len(sys.argv) == 2 else sys.exit(__doc__)
