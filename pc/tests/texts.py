"""Every text of the program has its translation, with the same blanks. Usage: texts.py"""
import json, re
from pathlib import Path
HERE = Path(__file__).resolve().parents[1]
langs = {p.stem: json.loads(p.read_text()) for p in sorted(HERE.glob("lang/*.json"))}
used = []
for f in [*HERE.glob("src/**/*.rs"), *HERE.glob("ui/*.slint")]:
    s = f.read_text().split("#[cfg(test)]")[0]
    used += re.findall(r'Tr\.t\("((?:[^"\\]|\\.)*)"' if f.suffix == ".slint" else r'(?<![a-z_])(?:t|tf|self\.busy)\(\s*"((?:[^"\\]|\\.)+)"', s)
    if f.name == "pcart.rs":
        used += [m for block in re.findall(r"pub const (?:FORMS|COLORS|LIGHTS).*?;\n", s, re.S) for m in re.findall(r'''\((?:'.'|"[a-z]+"), "([^"]+)"''', block)]
    if f.name == "main.rs":
        used += re.search(r't\(\[(.*?)\]', s)[1].replace('"', "").split(", ")
    used += re.findall(r'self\.tell\(r, "([^"]+)"', s)
named = ("Windows clásico", "Apple de colores")
for code, texts in langs.items():
    missing = sorted({u for u in used if not texts.get(u)})
    blanks = [k for k, v in texts.items() if k.count("{}") != v.count("{}")]
    extra = [k for k in texts if k not in used and k not in named]
    assert not missing and not blanks and not extra, (code, missing, blanks, extra)
shown = re.findall(r'^    \("([a-z]+)", "', (HERE / "src/lang.rs").read_text(), re.M)
assert sorted(shown) == sorted([*langs, "es"]), shown
print(len(set(used)), "texts in", len(shown), "languages: OK")
