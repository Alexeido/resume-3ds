"""Every text of the program has its translation, with the same blanks. Usage: texts.py"""
import json, re
from pathlib import Path
HERE = Path(__file__).resolve().parents[1]
en = json.loads((HERE / "lang/en.json").read_text())
used = []
for f in [*HERE.glob("src/**/*.rs"), *HERE.glob("ui/*.slint")]:
    s = f.read_text().split("#[cfg(test)]")[0]
    used += re.findall(r'Tr\.t\("((?:[^"\\]|\\.)*)"' if f.suffix == ".slint" else r'(?<![a-z_])(?:t|tf|self\.busy)\(\s*"((?:[^"\\]|\\.)+)"', s)
    if f.name == "pcart.rs":
        used += [m for block in re.findall(r"pub const (?:FORMS|COLORS|LIGHTS).*?;\n", s, re.S) for m in re.findall(r'''\((?:'.'|"[a-z]+"), "([^"]+)"''', block)]
    if f.name == "main.rs":
        used += re.search(r't\(\[(.*?)\]', s)[1].replace('"', "").split(", ")
    used += re.findall(r'self\.tell\(r, "([^"]+)"', s)
missing = sorted({u for u in used if u not in en})
blanks = [k for k, v in en.items() if k.count("{}") != v.count("{}")]
extra = [k for k in en if k not in used and k not in ("Windows clásico", "Apple de colores")]
assert not missing and not blanks and not extra, (missing, blanks, extra)
print(len(set(used)), "texts: OK")
