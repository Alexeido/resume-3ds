"""El motor compilado para la 3DS, en el emulador Azahar, contra el servidor real.
Uso: test_emu.py FRONTEND azahar_libretro.so build/emu_engine.3dsx build/simcon
(FRONTEND es tests/emu_frontend.c compilado; el nucleo se baja de las versiones de Azahar)"""
import os, shutil, subprocess, sys, tempfile, time
from concurrent.futures import ThreadPoolExecutor
from datetime import datetime
from pathlib import Path
from zoneinfo import ZoneInfo
from fake_github import GitHub, Repo
from proxy import Proxy, chunked, make_cert

FE, CORE, APP, SIM = (str(Path(p).resolve()) for p in sys.argv[1:5])
SERVER = [sys.executable, str(Path(__file__).resolve().parent.parent / "server/savesync_server.py")]
TMP = Path(tempfile.mkdtemp(prefix="savesync-emu-"))
A = "0004000000010100"
DIRS = ("state", "req", "backups", "tmp")


def fill(base, files):
    shutil.rmtree(base, ignore_errors=True)
    base.mkdir(parents=True)
    for n, d in files.items():
        p = base / n
        p.parent.mkdir(parents=True, exist_ok=True)
        p.mkdir() if d is None else p.write_bytes(d)


def tree(base):
    return {str(p.relative_to(base)): None if p.is_dir() else p.read_bytes()
            for p in base.rglob("*") if p.is_file() or not any(p.iterdir())}


class Emu:
    stack = 0

    def __init__(self, name):
        self.name, self.root = name, TMP / name
        self.sd = self.root / "Azahar/sdmc"
        self.app = self.sd / "3ds/SaveSync"
        self.save = self.sd / f"Nintendo 3DS/{'0' * 32}/{'0' * 32}/title/00040000/00010100/data/00000001"
        for d in DIRS:
            (self.app / d).mkdir(parents=True)

    def run(self, cmd):
        (self.sd / "emu.txt").write_text(cmd + "\n")
        out = self.sd / "emu.out"
        out.unlink(missing_ok=True)
        r = subprocess.run([FE, CORE, APP, str(self.root), f"until:{out}:3000"], env={**os.environ, "FE_LOG": "1"},
                           capture_output=True, text=True, errors="replace", timeout=50)
        text = out.read_text() if out.exists() else ""
        self.log = r.stderr
        assert r.returncode == 0 and "FIN " in text, (self.name, cmd, r.returncode, text, r.stderr[-1500:])
        end = text.split("FIN ")[1].split()
        assert end[2] == "0", "una partida quedo reservada"
        Emu.stack = max(Emu.stack, int(end[3]))
        print(f"  {self.name}: {cmd.split()[0]} -> {text.strip()!r}")
        return int(end[0]), end[1] == "1"

    def state(self):
        f = (self.app / "state" / (A + ".txt")).read_text().split()
        return f[4], int(f[2]), int(f[5])


def clock(zone):
    """El otro modulo: pregunta la hora a internet y la pone."""
    root = TMP / "reloj" / zone.replace("/", "-")
    app = root / "Azahar/sdmc/3ds/SaveSync"
    app.mkdir(parents=True)
    (app / "clock.txt").write_text(zone)
    (app / "clock.now").write_text("1")
    r = subprocess.run([FE, CORE, str(Path(APP).parent / "emu_clock.3dsx"), str(root), "w:400"], capture_output=True, text=True, errors="replace", timeout=50)
    last = (app / "clock.last")
    assert last.exists(), r.stderr[-1500:]
    local, off, res = last.read_text().split()
    now = time.time()
    want = now + datetime.now(ZoneInfo(zone)).utcoffset().total_seconds()
    assert int(res, 16) == 0 and -45 < int(local) - want < 3, (zone, local, off, res, want)
    assert not (app / "clock.now").exists()
    print(f"  reloj: {zone}: iba {off} s mal, puesto en hora")


def cli(*a, stdin=""):
    r = subprocess.run([*SERVER, "--data", str(TMP / "data"), *a], input=stdin, capture_output=True, text=True)
    assert r.returncode == 0, r.stderr
    return r.stdout.strip()


def module():
    """El modulo de sincronizacion entero (tests/emu_module.c): que arranque, conteste y acabe."""
    root = TMP / "modulo"
    sd = root / "Azahar/sdmc"
    (sd / "3ds/SaveSync").mkdir(parents=True)
    r = subprocess.run([FE, CORE, str(Path(APP).parent / "emu_module.3dsx"), str(root), f"until:{sd / 'emu.out'}:2500"],
                       capture_output=True, text=True, errors="replace", timeout=50)
    assert (sd / "emu.out").exists(), r.stderr[-1500:]
    end = dict(w.split("=") for w in (sd / "emu.out").read_text().split()[1:])
    assert end["conectado"] == end["vueltas"] == end["acabado"] == "1" and int(end["respuestas"]) > 0, end
    log = (sd / "3ds/SaveSync/log.txt").read_text()
    assert "iniciado" in log and "falta emparejar" in log and "detenido" in log, log
    print("  modulo entero: arranca, contesta y acaba")


def github():
    """El mismo motor guardando en GitHub, sin servidor: una consola emulada y una del PC."""
    gh = GitHub(Repo("ana/partidas-3ds"))
    x, pc = Emu("github"), TMP / "github-pc"
    for d in ("3ds/SaveSync/" + d for d in DIRS):
        (pc / d).mkdir(parents=True)
    sim = lambda root, *a: subprocess.run([SIM, *a], env={"SIM_ROOT": str(root), "SIM_GITHUB": str(gh.port)}, capture_output=True).returncode
    assert sim(x.sd, "github", "Emulada") == sim(pc, "github", "PC") == 0
    (x.sd / "github.txt").write_text(str(gh.port))
    (pc / "3ds/SaveSync/games.txt").write_text(A + "\n")
    one, two = {"main": os.urandom(300_000), "sub/b": b"x" * 40000}, {"main": os.urandom(70_001)}
    fill(pc / "saves" / A, one)
    assert sim(pc, "sync") == 0
    fill(x.save, {"main": b"nueva"})
    (x.app / "games.txt").write_text(A + "\n"); (x.app / "req" / (A + ".txt")).write_text("cloud 1")
    gh.access.clear()  # y de paso renueva el permiso
    assert x.run("sync") == (0, False) and x.run("sync") == (0, False)
    if x.state()[0] == "C":
        (x.app / "req" / (A + ".txt")).write_text("cloud 1"); assert x.run("sync")[0] == 0
    assert tree(x.save) == one and x.state() == ("O", 1, 1), x.state()
    fill(x.save, two)
    assert x.run("sync") == (0, False) and x.state() == ("O", 2, 2)
    assert sim(pc, "sync") == 0 and tree(pc / "saves" / A) == two
    gh.shutdown()


def real_github():
    """Contra github.com, con un permiso inventado: comprueba el certificado y contesta que no."""
    x = Emu("github-real")
    (x.app / "server.txt").write_text("GH1 nadie/nada main 0123456789abcdef 0123456789abcdef\n")
    (x.app / "github.txt").write_text("Iv23prueba ghu_inventado ghr_inventado\n")
    r = x.run("sync")[0]
    assert r % 100 in (2, 3, 4), r
    print("  github.com: " + ("certificado bueno" if r % 100 == 4 else "SIN INTERNET, no se ha probado"))


with ThreadPoolExecutor(5) as pool:
    jobs = [pool.submit(github), pool.submit(real_github), pool.submit(clock, "Europe/Madrid"), pool.submit(clock, "Asia/Tokyo"), pool.submit(module)]
    for j in jobs:
        j.result()

V1 = {"main": os.urandom(300_000), "sub/perfil ñ": b"x" * 40000, "sub/vacio": b"", "carpeta vacia": None}
V2 = {"main": b"otra partida" * 3000, "nuevo/a/b": os.urandom(17000)}
srv = None
try:
    cli("adduser", "ana", stdin="contrasena1\n")
    srv = subprocess.Popen([*SERVER, "--data", str(TMP / "data"), "serve", "--host", "127.0.0.1", "--port", "0", "--tunnel-port", "0"],
                           stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
    tunnel, port = (int(srv.stdout.readline().strip().rsplit(":", 1)[1]) for _ in range(2))
    addr = f"127.0.0.1:{port}"
    # salon va por HTTP en la red local; viaje, por TLS y a trozos, como por un tunel.
    tls = Proxy(tunnel, chunked, make_cert(TMP, "ec"))
    where = {"salon": addr, "viaje": f"https://127.0.0.1:{tls.port}"}
    x, y = Emu("salon"), Emu("viaje")
    codes = [cli("code", "ana") for _ in range(3)]
    with ThreadPoolExecutor(2) as ex:
        assert list(ex.map(lambda t: t[0].run(f"pair {where[t[0].name]} {t[1]} {t[0].name}"), zip((x, y), codes))) == [(0, False)] * 2

    # Una tercera consola, del PC, sube una partida con valor seguro.
    pc = TMP / "pc"
    for d in DIRS:
        (pc / "3ds/SaveSync" / d).mkdir(parents=True)
    (pc / "secure").mkdir()
    env = {"SIM_ROOT": str(pc)}
    sim = lambda *a: subprocess.run([SIM, *a], env=env, capture_output=True, text=True)
    assert sim("pair", addr, codes[2], "pc").returncode == 0
    (pc / "3ds/SaveSync/games.txt").write_text(A + "\n")
    fill(pc / "saves" / A, V1); (pc / "secure" / A).write_text("1234abcd5678")
    assert sim("sync").returncode == 0

    # salon no tiene partida; viaje tiene otra: pregunta y elige la nube.
    fill(y.save, {"main": b"nueva"})
    with ThreadPoolExecutor(2) as ex:
        assert list(ex.map(lambda e: e.run("sync"), (x, y))) == [(0, False)] * 2
    assert x.state() == ("N", 0, 1) and y.state() == ("C", 0, 1), (x.state(), y.state())
    assert (y.app / "games.txt").read_text().split() == [A]
    (y.app / "req" / (A + ".txt")).write_text("cloud 1")
    assert y.run("sync") == (0, False)
    assert tree(y.save) == V1 and y.state() == ("O", 1, 1)
    # El emulador no guarda el valor seguro, pero deja ver que se le pide bien.
    assert "value=0x00001234abcd5678 secure_value_slot=0x00001000 unqiue_id=0x00000101 title_variation=0x00" in y.log
    assert len(list((y.app / "backups").iterdir())) == 1 and not list((y.app / "tmp").iterdir())
    assert not (y.app / "restore.txt").exists()

    # Se juega en viaje; el PC lo recibe.
    fill(y.save, V2)
    assert y.run("sync") == (0, False) and y.state() == ("O", 2, 2)
    assert sim("sync").returncode == 0
    assert tree(pc / "saves" / A) == V2

    # Una escritura a medias se termina en la siguiente vuelta.
    blob = next((TMP / "data/saves").rglob("00000001.sspk"))
    shutil.copy(blob, y.app / "tmp/corte.sspk")
    (y.app / "restore.txt").write_text(f"{A} /3ds/SaveSync/tmp/corte.sspk\n")
    fill(y.save, {"main": b"a medias"})
    assert y.run("sync")[0] == 0
    assert tree(y.save) == V1 and not (y.app / "restore.txt").exists()
    assert 0 < Emu.stack < 0x5000, Emu.stack
    print(f"emulador: OK (pila del motor: {Emu.stack} de {0x6000} bytes)")
finally:
    if srv:
        srv.terminate()
shutil.rmtree(TMP)
