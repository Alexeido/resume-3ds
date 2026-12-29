"""Cabecera con la aplicacion de GitHub y los QR de sus paginas. Uso: github.py CLIENT_ID SLUG OAUTH_ID > build/ghapp.h"""
import sys
from pathlib import Path
sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "server"))
import qr

client, slug, oauth = sys.argv[1:4]
assert bool(client) == bool(slug), "github.mk: van los dos o ninguno"
urls = {"Login": "https://github.com/login/device",
        "New": "https://github.com/new?name=partidas-3ds&visibility=private",
        "Give": f"https://github.com/apps/{slug or 'resume'}/installations/new"}
print(f'// Generado por app/art/github.py a partir de github.mk.\n#pragma once\n#define GH_CLIENT "{client}"\n#define GH_SLUG "{slug}"\n#define GH_OAUTH "{oauth}" // vale para toda la cuenta\n#define GH_ANY (GH_CLIENT[0] || GH_OAUTH[0])')
print("typedef struct { int size; const char *bits; } GhQr; // una letra por cuadro: # negro")
for name, url in urls.items():
    m = qr.matrix(url)
    print(f"// {url}\nstatic const GhQr ghQr{name} = {{{len(m)},")
    print("\n".join('    "' + "".join("#" if c else "." for c in row) + '"' for row in m) + "};")
