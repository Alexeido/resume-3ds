"""The licences of every library inside the program. Usage: licences.py CARGO_HOME OUT TARGET"""
import re, subprocess, sys
from pathlib import Path
home, out = Path(sys.argv[1]), Path(sys.argv[2])
tree = subprocess.run(["cargo", "tree", "--locked", "--prefix", "none", "-e", "normal", "--target", sys.argv[3], "-f", "{p}\t{l}\t{r}"], capture_output=True, text=True, check=True).stdout
crates = sorted({l.replace(" (*)", "") for l in tree.splitlines() if l.strip()})
texts, parts = {}, []
for l in crates:
    p, licence, url = (l.split("\t") + ["", ""])[:3]
    name, version = p.split()[:2]
    if name == "resume-pc": continue
    d = next(iter(home.glob(f"registry/src/*/{name}-{version.lstrip('v')}")), None)
    assert d and licence, l
    files = [f for f in sorted(d.iterdir()) if f.is_file() and re.match(r"(?i)(licen[cs]e|copying|notice|copyright|unlicense)", f.name)]
    refs = []
    for f in files:
        t = f.read_text(errors="replace").strip()
        refs.append(texts.setdefault(t, len(texts) + 1))
    parts.append(f"{name} {version}  [{licence}]  {url}" + ("  texts: " + ", ".join(map(str, sorted(set(refs)))) if refs else ""))
line = "=" * 78
out.write_text(f"\n{line}\nLibraries inside Resume for PC\n{line}\n\n" + "\n".join(parts) + "\n\nSlint is used under the GNU General Public License, version 3.\n"
               + ("The .exe includes parts of the mingw-w64 runtime (https://www.mingw-w64.org, mostly public domain and the Zope Public License 2.1)\nand of GCC's (GPL-3.0 with the GCC Runtime Library Exception).\n" if "windows" in sys.argv[3] else "") + "\n"
               + "\n".join(f"{line}\nText {n}\n{line}\n\n{t}\n" for t, n in sorted(texts.items(), key=lambda x: x[1])))
print(len(parts), "libraries,", len(texts), "texts")
