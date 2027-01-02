"""The program for PC against a fake GitHub, sharing the account with a simulated console. The emulator is
a process called "azahar" that holds the game open, which is how the real one is told apart.
Usage: test_pc.py RESUME_BUILT_WITH_test-hooks build/simcon_gh
With the .exe it runs in Wine: the console, which is simulated, only exists for Linux."""
import hashlib, io, os, re, shutil, struct, subprocess, sys, tarfile, tempfile, threading, time, zipfile
from pathlib import Path
sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tests"))
from fake_github import GitHub, Repo
from test_pc_common import rom

EXE, SIM = (str(Path(p).resolve()) for p in sys.argv[1:3])
WINE = ["wine"] if EXE.endswith(".exe") else []
win = lambda p: f"Z:{p}" if WINE else str(p)
TMP = Path(tempfile.mkdtemp(prefix="resume-pc-"))
A, B, C = "0004000000055D00", "000400000011C400", "00040000001B5000"
passed = 0


def eq(got, want, what=""):
    global passed
    assert got == want, f"{what}: {got!r} != {want!r}"
    passed += 1


class Console:
    def __init__(self, gh, name):
        self.root, self.port, self.name = TMP / name, gh.port, name
        for d in ("3ds/SaveSync/state", "3ds/SaveSync/req", "3ds/SaveSync/backups", "3ds/SaveSync/tmp", "saves", "secure"):
            (self.root / d).mkdir(parents=True)

    def run(self, *args):
        r = subprocess.run([SIM, *args], env={"SIM_ROOT": str(self.root), "SIM_GITHUB": str(self.port), "PATH": os.environ["PATH"]}, capture_output=True, timeout=60)
        return r.returncode, (r.stdout + r.stderr).decode(errors="replace")

    def ok(self, *args):
        eq(self.run(*args)[0], 0, args)

    def select(self, *tids):
        (self.root / "3ds/SaveSync/games.txt").write_text("".join(t + "\n" for t in tids))

    def save(self, tid, data=None):
        d = self.root / "saves" / tid
        if data is not None:
            (d / "sub").mkdir(parents=True, exist_ok=True)
            (d / "main").write_bytes(data)
            (d / "sub/b ñ").write_bytes(data[::-1])
        return {str(p.relative_to(d)): p.read_bytes() for p in d.rglob("*") if p.is_file()}

    def state(self, tid):
        return (self.root / f"3ds/SaveSync/state/{tid}.txt").read_text().split()[4]


class PC:
    def __init__(self, gh, name, home=None, **more):
        self.more = more
        self.name, self.home, self.port = name, home or TMP / name, gh.port
        self.data, self.user = self.home / "data", self.home / ("roaming/Azahar" if WINE else ".local/share/azahar-emu")
        self.roms = self.home / "juegos ñ"
        self.roms.mkdir(parents=True, exist_ok=True)
        (self.user / "sdmc").mkdir(parents=True, exist_ok=True)
        (self.user / "config").mkdir(exist_ok=True)
        (self.user / "config/qt-config.ini").write_text(f"[UI]\nPaths\\gamedirs\\1\\path=INSTALLED\nPaths\\gamedirs\\2\\path={win(self.roms)}\nPaths\\gamedirs\\2\\deep_scan=false\n")
        self.emulator = None
        self.start()

    def start(self):
        env = {"HOME": str(self.home), "RESUME_DATA": win(self.data), "RESUME_GH": str(self.port), "RESUME_NO_KEYRING": "1", "RESUME_FAST": "1", "LANG": "es_ES.UTF-8", "PATH": "/usr/bin:/bin", **self.more}
        if WINE:
            env = {**os.environ, **env, "HOME": os.environ["HOME"], "RESUME_APPDATA": win(self.home / "roaming"), "LC_ALL": "es_ES.UTF-8", "WINEDEBUG": "-all"}
        self.p = subprocess.Popen([*WINE, self.more.get("EXE", EXE), "test"], env=env, encoding="utf-8", stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        self.lines, self.new = [], threading.Condition()
        threading.Thread(target=self.read, args=(self.p,), daemon=True).start()

    def read(self, p):
        for l in p.stdout:
            with self.new:
                self.lines.append(l.rstrip("\r\n"))
                self.new.notify_all()

    def stop(self, hard=False):
        if hard and WINE:
            subprocess.run(["wine", "taskkill", "/f", "/im", Path(EXE).name], capture_output=True)
            self.p.wait(25)
            return
        self.p.kill() if hard else self.p.stdin.close()
        eq(self.p.wait(25), -9 if hard else 0, "exit")

    def say(self, *words):
        self.p.stdin.write("\t".join(map(str, words)) + "\n")
        self.p.stdin.flush()

    def until(self, what, limit=30):
        end = time.time() + limit
        with self.new:
            while not any(l.startswith(what) for l in self.lines):
                assert time.time() < end and self.p.poll() is None, (what, self.lines[-20:], self.log())
                self.new.wait(0.5)
            i = next(i for i, l in enumerate(self.lines) if l.startswith(what))
            got = self.lines[i]
            del self.lines[:i + 1]
            return got

    def do(self, *words):
        """An order and how everything is afterwards."""
        self.say(*words)
        return self.look()

    def look(self):
        self.say("view")
        self.head = self.until("view ")
        out = {"game": {}, "device": [], "match": [], "version": []}
        end = time.time() + 40
        while True:
            with self.new:
                while not self.lines:
                    assert time.time() < end, self.log()
                    self.new.wait(0.5)
                l = self.lines.pop(0)
            if l == "end":
                return out
            k, _, rest = l.partition(" ")
            if k == "game":
                w = rest.split(" ", 12)
                out["game"][w[0]] = dict([("state", w[1])] + [x.split("=", 1) for x in w[2:12]], name=w[12])
            elif k in out:
                out[k].append(rest.split(" "))

    def dir(self, tid):
        return self.user / "sdmc/Nintendo 3DS" / ("0" * 32) / ("0" * 32) / "title/00040000" / tid[8:].lower() / "data/00000001"

    def save(self, tid, data=None):
        d = self.dir(tid)
        if data is not None:
            (d / "sub").mkdir(parents=True, exist_ok=True)
            (d / "main").write_bytes(data)
            (d / "sub/b ñ").write_bytes(data[::-1])
        return {str(p.relative_to(d)): p.read_bytes() for p in d.rglob("*") if p.is_file()}

    def play(self, path, appimage=False):
        if WINE:
            exe = TMP / "bin/azahar.exe"
            exe.parent.mkdir(exist_ok=True)
            if not exe.exists():
                shutil.copy(EXE, exe)
            self.emulator = subprocess.Popen(["wine", exe, "hold", win(path)], env={**os.environ, "WINEDEBUG": "-all"})
            return
        exe, wrapped = TMP / "bin/azahar", TMP / "bin/AppRun.wrapped"
        if not exe.exists():
            exe.parent.mkdir(exist_ok=True)
            shutil.copy("/bin/sleep", exe)
            wrapped.symlink_to("azahar")
        exe = wrapped if appimage else exe  # the official AppImage starts it through that name
        with open(path, "rb") as f:
            self.emulator = subprocess.Popen([exe, "100"], stdin=f)

    def close(self):
        if WINE:
            subprocess.run(["wine", "taskkill", "/f", "/im", "azahar.exe"], capture_output=True)
        self.emulator.kill()
        self.emulator.wait()

    def log(self):
        f = self.data / "log.txt"
        return f.read_text()[-3000:] if f.exists() else ""

    def join(self):
        self.say("login")
        eq(self.until("done join"), "done join true", self.log())
        before = self.look()["game"]
        self.do("me", self.name, "pc-tower-black-1p-cachyos")
        self.say("ready")
        return before


def wait(pc, what, limit=25):
    end = time.time() + limit
    while not what():
        assert time.time() < end, pc.log()
        time.sleep(0.3)


def own_server():
    """The same, with one's own server instead of GitHub."""
    server = [sys.executable, "-B", str(Path(__file__).resolve().parents[2] / "server/savesync_server.py"), "--data", str(TMP / "server")]
    p = subprocess.Popen([*server, "serve", "--host", "127.0.0.1", "--port", "0", "--tunnel-port", "0"], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
    try:
        line = next(l for l in p.stdout if "Escuchando" in l)
        address = "127.0.0.1:" + line.rsplit(":", 1)[1].strip()
        cli = lambda *a: subprocess.run([*server, *a], input="password1\npassword1\n", capture_output=True, text=True).stdout.strip()
        cli("adduser", "ana")
        gh = GitHub()
        ds = Console(gh, "Azul")
        ds.ok("pair", address, cli("code", "ana"), "Azul")
        ds.select(A)
        ds.save(A, b"del servidor" * 99)
        ds.ok("sync")
        pc = PC(gh, "Sobremesa")
        (pc.roms / "x.cxi").write_bytes(rom(A, "Pokémon X"))
        pc.say("pair", address, "ABCD-EFGH-JKLM")
        eq(pc.until("done join"), "done join false", "made-up code")
        pc.say("pair", address, cli("code", "ana"))
        eq(pc.until("done join"), "done join true", pc.log())
        pc.do("me", "Sobremesa", "pc-mini-white-00-win11")
        v = pc.do("ready")
        eq((v["game"][A]["state"], pc.save(A)), ("O", ds.save(A)), pc.log())
        eq([d[2] for d in v["device"] if d[1] == "Sobremesa"], ["pc-mini-white-00-win11"])
        pc.save(A, b"vuelta" * 500)
        eq(pc.do("sync")["game"][A]["v"], "2")
        ds.ok("sync")
        eq(ds.save(A), pc.save(A))
        v = pc.do("remove", next(d[0] for d in v["device"] if d[1] == "Azul"))
        eq(([d[1] for d in v["device"]], ds.run("sync")[0] % 100), (["Sobremesa"], 4), pc.log())
        pc.stop()
    finally:
        p.terminate()
        p.wait()


def publish(gh, version, exe):
    """A release with the package as pc/build.sh makes it, and the file that tells about it."""
    name, b = f"resume-{version}-{'windows' if WINE else 'linux'}-x86_64", io.BytesIO()
    if WINE:
        with zipfile.ZipFile(b, "w", zipfile.ZIP_DEFLATED) as z:
            z.writestr(f"{name}/LICENSE.txt", "x" * 700)
            z.writestr(f"{name}/Resume.exe", exe)
    else:
        with tarfile.open(fileobj=b, mode="w:gz") as z:
            for n, d in (("LICENSE.txt", b"x" * 700), ("resume", exe)):
                i = tarfile.TarInfo(f"{name}/{n}")
                i.size = len(d)
                z.addfile(i, io.BytesIO(d))
    file = name + (".zip" if WINE else ".tar.gz")
    gh.assets = {("v7.0.0", file): b.getvalue()}
    gh.latest = {"windows" if WINE else "linux": f"version {version}\nrelease v7.0.0\n{hashlib.sha256(b.getvalue()).hexdigest()}  {file}\n",
                 "linux" if WINE else "windows": "version 99.0.0\n", "3ds": "version 99.0.0\n"}


def new_version(gh):
    """The program changes itself: only to something newer, whole, and that can start here."""
    exe = Path(EXE).read_bytes()
    now = re.search(r'^version = "(.+)"', (Path(__file__).parents[1] / "Cargo.toml").read_text(), re.M)[1]
    (TMP / "bin/app").mkdir(parents=True)
    mine = TMP / "bin/app" / ("Resume.exe" if WINE else "resume")
    shutil.copy(EXE, mine)
    old = exe + b"the old one"
    mine.write_bytes(old)
    gh.latest = {}
    pc = PC(gh, "Nuevo", EXE=str(mine), RESUME_VERSION=now)
    update = lambda: re.match(r'view update="(.*?)" status=(.*?) busy', pc.head).groups()
    pc.do("look")
    eq(update(), ("", '(Good, "Tienes la última versión de Resume.")'))
    publish(gh, now, exe)
    pc.do("look")
    eq(update()[0], "", "the same one")
    pc.stop()

    # It finds it by itself, and only asks once a day
    (pc.data / "update.txt").unlink()
    pc.more["RESUME_VERSION"] = "0.0.1"
    latest, gh.latest = gh.latest, {}
    pc.start()
    pc.do("look")
    eq(update()[0], "", "nothing published")
    gh.latest = latest
    pc.stop()
    (pc.data / "update.txt").unlink()
    pc.start()
    end = time.time() + 30
    while "hay una version nueva" not in pc.log():
        assert time.time() < end, pc.log()
        time.sleep(0.3)
    pc.look()
    eq(update()[0], now)
    pc.stop()
    asked = len([r for r in gh.requests if "/raw/HEAD/" in r])
    pc.start()
    time.sleep(8)
    pc.look()
    eq((update()[0], len([r for r in gh.requests if "/raw/HEAD/" in r])), (now, asked), "once a day")

    # Nothing changes with a damaged download, without network, or with a program that doesn't work here
    for what in ("damaged", "missing", "cut", "broken"):
        publish(gh, now, b"nothing that runs" * 99 if what == "broken" else exe)
        for k, d in list(gh.assets.items()):
            if what == "damaged": gh.assets[k] = d[:-9] + b"damaged!!"
            if what == "missing": del gh.assets[k]
        gh.before = (lambda p: "cut" if "/asset/" in p else None) if what == "cut" else None
        pc.say("update")
        eq(pc.until("done update"), "done update false", what)
        pc.look()
        assert "Bad" in update()[1], (what, pc.head)
        eq((mine.read_bytes() == old, sorted(p.name for p in mine.parent.iterdir())), (True, [mine.name]), what)
    gh.before = None
    publish(gh, now, exe)
    pc.say("update")
    eq(pc.until("done update"), "done update true", pc.log())
    eq(mine.read_bytes() == exe, True, "the new one is in its place")
    pc.stop()
    pc.more["RESUME_VERSION"] = now
    pc.start()
    pc.look()
    eq(update(), ("", f'(Good, "Resume se ha actualizado a la versión {now}.")'))
    eq([p.name for p in mine.parent.iterdir()], [mine.name], "nothing is left of the old one")
    pc.stop()


def main():
    gh = GitHub()
    gh.interval = 1
    ds = Console(gh, "Majora")
    ds.ok("github-todo", "Majora")
    ds.select(A, B)
    (ds.root / "secure" / B).write_text("1234")
    ds.save(A, b"primera" * 900)
    ds.save(B, b"rubi" * 5000)
    ds.ok("sync")

    # ---- The computer joins: it brings every save, also those of games it doesn't have ----
    pc = PC(gh, "Torre")
    (pc.roms / "x.cxi").write_bytes(rom(A, "Pokémon X"))
    (pc.roms / "solo.3ds").write_bytes(rom(C, "Solo aquí"))
    g = pc.join()
    eq({t: x["sel"] for t, x in g.items()}, {A: "1", B: "1", C: "0"}, "the account's choice, before the first sync")
    v = pc.look()
    g = v["game"]
    eq((g[A]["state"], g[A]["here"], g[A]["sel"], g[A]["v"]), ("O", "1", "1", "1"), pc.log())
    eq((g[B]["state"], g[B]["here"], g[B]["early"], g[B]["mine"]), ("O", "1", "1", "0"), "its save, but the account doesn't think the game is here")
    eq((g[A]["early"], g[A]["mine"]), ("0", "1"))
    eq((g[C]["here"], g[C]["sel"], g[C]["name"]), ("1", "0", "Solo aquí"))
    eq(pc.save(A), ds.save(A), "same files")
    eq(struct.unpack("<4I", pc.dir(A).with_name("00000001.metadata").read_bytes())[0], 0x65800, "size, from the game")
    size = lambda t: struct.unpack("<4I", pc.dir(t).with_name("00000001.metadata").read_bytes())[0]
    eq((pc.save(B), size(B)), (ds.save(B), 0x80000), "waiting for its game")
    eq(sorted(p.name for p in pc.dir(A).parent.iterdir()), ["00000001", "00000001.metadata"], "nothing left behind")
    me = next(d for d in v["device"] if d[1] == "Torre")
    eq((me[2], len(me[3])), ("pc-tower-black-1p-cachyos", 16))
    eq(not WINE and any("github.txt" in p.name and p.stat().st_mode & 0o77 for p in pc.data.iterdir()), False, "the permission is only the user's")
    eq("gho_" in pc.log(), False)

    # ---- Back and forth ----
    pc.save(A, b"desde el pc" * 700)
    eq(pc.do("sync")["game"][A]["v"], "2", pc.log())
    ds.ok("sync")
    eq(ds.save(A), pc.save(A), "to the console")
    ds.save(A, b"desde la consola" * 500)
    ds.ok("sync")
    eq(pc.do("sync")["game"][A]["v"], "3")
    eq(pc.save(A), ds.save(A), "to the computer")

    # ---- Both changed: nobody chooses on their own; then the cloud's, and back ----
    pc.save(A, b"aqui")
    ds.save(A, b"alli")
    ds.ok("sync")
    pc.say("sync")
    eq(pc.until("notify ").split("|")[0], "notify Juego ñ 351488", "it warns, with the name the account already had")
    eq(pc.look()["game"][A]["state"], "C")
    eq(pc.save(A)["main"], b"aqui")
    eq(pc.do("choose", A, "cloud")["game"][A]["state"], "O", pc.log())
    eq(pc.save(A)["main"], b"alli")
    eq(pc.do("choose", A, "undo")["game"][A]["v"], "5", "and it goes up as the new one")
    eq(pc.save(A)["main"], b"aqui")
    ds.ok("sync")
    eq(ds.save(A)["main"], b"aqui")

    # ---- With the game open nothing is written; the others do go on ----
    (pc.roms / "Rubí (EUR)").mkdir()
    (pc.roms / "Rubí (EUR)/or.cxi").write_bytes(rom(B, "Pokémon Rubí Omega")[:0x90])  # still being copied
    time.sleep(4)
    (pc.roms / "Rubí (EUR)/or.cxi").write_bytes(rom(B, "Pokémon Rubí Omega"))
    wait(pc, lambda: "juego nuevo" in pc.log())
    g = pc.look()["game"][B]
    eq((g["early"], g["mine"], g["state"], size(B)), ("0", "1", "O", 0x65800), "noticed by itself")
    ds.save(A, b"mas nueva")
    ds.save(B, b"otra")
    ds.ok("sync")
    pc.lines.clear()
    pc.play(pc.roms / "x.cxi")
    eq("Cierra el juego" in pc.until("notify "), True, "on opening it, without waiting for the next look")
    v = pc.do("sync")
    eq((v["game"][A]["open"], v["game"][A]["state"], pc.save(A)["main"]), ("1", "O", b"aqui"), pc.log())
    eq(pc.save(B), ds.save(B), "another game, downloaded meanwhile")
    pc.say("import", A, win(pc.roms / "x.cxi"))
    eq(pc.until("done file"), "done file false")
    pc.close()
    wait(pc, lambda: pc.save(A)["main"] == b"mas nueva")
    eq(pc.look()["game"][A]["open"], "0", "downloaded on closing, without asking")

    # ---- What is saved while playing goes up by itself ----
    pc.play(pc.roms / "x.cxi", appimage=True)
    time.sleep(4)
    pc.save(A, b"jugando" * 1000)
    end = time.time() + 25
    while "subida la version 7" not in pc.log():
        assert time.time() < end, pc.log()
        time.sleep(0.3)
    ds.ok("sync")
    eq(ds.save(A)["main"], b"jugando" * 1000)
    pc.close()

    # ---- Something open that can't be recognised: nothing is touched ----
    (pc.roms / "cosa.3dsx").write_bytes(b"3DSX" + bytes(5000))
    pc.play(pc.roms / "cosa.3dsx")
    ds.save(A, b"otra mas")
    ds.ok("sync")
    pc.do("sync")
    eq(pc.save(A)["main"], b"jugando" * 1000)
    pc.close()
    time.sleep(4)
    pc.look()
    eq(pc.save(A)["main"], b"otra mas")

    # ---- Where the games are: a folder chosen here, and one that is only known because its game was opened ----
    C2, D2 = "0004000000033500", "0004000000033600"
    for where, tid, file in (("mis juegos/uno/dos/tres", C2, "c.3ds"), ("suelto", D2, "d.cxi")):
        (pc.home / where).mkdir(parents=True)
        (pc.home / where / file).write_bytes(rom(tid, "Otro"))
    eq(C2 in pc.look()["game"], False)
    mine = win(pc.home / "mis juegos")
    eq(pc.do("folder", mine, 1)["game"][C2]["play"], "1")
    eq("Juegos encontrados: 1" in pc.head, True, pc.head)
    pc.do("folder", win(pc.home / "suelto/nada"), 1)
    eq("no hay juegos" in pc.head, True, pc.head)
    eq(C2 in pc.do("folder", mine, 0)["game"], False)
    pc.play(pc.home / "suelto/d.cxi")
    wait(pc, lambda: f"{D2}: juego nuevo en este PC" in pc.log())  # it looks when nobody asks it anything
    eq(pc.look()["game"][D2]["play"], "1")
    pc.close()
    wait(pc, lambda: f"{D2}: cerrado" in pc.log())
    eq(pc.look()["game"][D2]["play"], "1", "it is remembered once closed")

    # ---- History ----
    v = pc.do("history", A)
    eq([x[0] for x in v["version"]][:3], ["8", "7", "6"])
    eq((v["version"][0][1], v["version"][1][1]), ("Majora", "Torre"))
    eq([x[3] for x in pc.do("pin", A, 2, 1)["version"] if x[0] == "2"], ["1"])
    eq(pc.do("restore", A, 2)["game"][A]["v"], "9", pc.log())
    eq(pc.save(A)["main"], b"desde el pc" * 700)

    # ---- By hand ----
    z = TMP / "x.zip"
    pc.say("export", A, win(z))
    eq(pc.until("done file"), "done file true", pc.log())
    eq(sorted(zipfile.ZipFile(z).namelist()), ["main", "resume.txt", "sub/", "sub/b ñ"])
    pc.say("import", B, win(z))
    eq(pc.until("done file"), "done file false", "it is from another game")
    edited = TMP / "editada.zip"
    with zipfile.ZipFile(edited, "w") as f:
        f.writestr("main", b"editada fuera")
    pc.say("import", A, win(edited))
    eq(pc.until("done file"), "done file true", pc.log())
    eq((pc.look()["game"][A]["v"], pc.save(A)), ("10", {"main": b"editada fuera"}))
    ds.ok("sync")
    eq(ds.save(A), {"main": b"editada fuera"})
    pc.do("choose", A, "undo")
    eq(pc.save(A)["main"], b"desde el pc" * 700)

    # ---- Cut off between the two steps of putting a save in place ----
    pc.stop(hard=True)
    d = pc.dir(A)
    d.rename(d.with_name("00000001.resume-old"))
    d.with_name("00000001.resume-new").mkdir()
    pc.start()
    eq(pc.do("sync")["game"][A]["state"], "O", pc.log())
    eq(pc.save(A)["main"], b"desde el pc" * 700)
    eq(d.with_name("00000001.resume-old").exists(), False)

    # ---- Closing it at any moment: it always ends well, and the save is whole ----
    pc.stop()
    for i in range(40):
        pc.start()
        pc.say("sync")
        time.sleep(i * 0.0125)
        pc.stop()
    pc.start()
    eq((pc.do("sync")["game"][A]["state"], pc.save(A)["main"]), ("O", b"desde el pc" * 700), pc.log())

    # ---- Selecting and leaving ----
    eq(pc.do("select", C, 1)["game"][C]["sel"], "1")
    ds.ok("sync")
    eq(C in (ds.root / "3ds/SaveSync/games.txt").read_text(), True, "on the console too")
    eq(pc.do("select", C, 0)["game"][C]["sel"], "0")

    # ---- The same computer with its data wiped: it is recognised, and takes its place back ----
    pc.stop()
    shutil.rmtree(pc.data)
    pc.start()
    pc.say("login")
    eq(pc.until("done join"), "done join true")
    v = pc.look()
    eq([m[1] for m in v["match"]], ["Torre"])
    pc.do("adopt", v["match"][0][0])
    v = pc.do("ready")
    eq(sorted(d[1] for d in v["device"]), ["Majora", "Torre"])
    eq(v["game"][A]["state"], "O", pc.log())
    eq(pc.save(A)["main"], b"desde el pc" * 700)

    # ---- No connection: it says so, and touches nothing ----
    gh.before = lambda p: "cut"
    pc.do("sync")
    gh.before = None
    eq(pc.do("sync")["game"][A]["state"], "O")

    # ---- It closes because of an error: it is in the log, without the user's folder, and it offers to report it ----
    pc.say("crash")
    pc.p.wait(40)
    assert re.search(r"cierre inesperado: panicked at .* en ~[/\\]x\n", pc.log()), pc.log()
    pc.start()
    pc.do("sync")
    assert "se cerró por un error" in pc.head, pc.head
    token = (pc.data / "github.txt").read_text().split()[1]
    pc.say("report"); eq(pc.until("done report"), "done report true", pc.log())
    pc.say("report"); eq(pc.until("done report"), "done report true", "in the same issue")
    (title, body, again), = gh.issues
    assert title.startswith("Report: Resume PC ") and "Sent from the PC." in body and "**log.txt**" in body and "cierre inesperado" in body, (title, body[:300])
    for s in (token, "ana/resume-3ds-saves", *([] if WINE else [str(pc.home)])): assert s not in body, s
    pc.do("sync")
    assert "se cerró por un error" not in pc.head, pc.head
    v = pc.do("disconnect")
    eq((v["device"], v["game"][A]["v"], (pc.data / "server.txt").exists(), (pc.data / "github.txt").exists()), ([], "0", False, False))
    eq(pc.save(A)["main"], b"desde el pc" * 700)
    pc.stop()

    # ---- What is removed while setting up is removed from the account, and what is added is added ----
    pc.start()
    pc.say("login")
    eq(pc.until("done join"), "done join true")
    pc.do("select", B, 0)
    pc.do("select", C, 1)
    v = pc.do("ready")
    eq((v["game"][A]["sel"], v["game"][B]["sel"], v["game"][C]["sel"]), ("1", "0", "1"), pc.log())
    ds.ok("sync")
    eq(sorted((ds.root / "3ds/SaveSync/games.txt").read_text().split()), sorted([A, C]))
    pc.stop()

    # ---- A computer without an emulator is not an error ----
    shutil.rmtree(pc.user)
    shutil.rmtree(pc.data)
    pc.start()
    pc.join()
    eq(pc.look()["game"][A]["here"], "0")
    pc.stop()

    # ---- Too many saves: only those of the games that are here. And one added later on a console comes at once ----
    pc = PC(gh, "Chico", RESUME_ENOUGH="1")
    pc.join()
    g = pc.look()["game"][A]
    eq((g["here"], g["state"], pc.dir(A).exists()), ("0", "N", False), pc.log())
    (pc.roms / "x.cxi").write_bytes(rom(A, "Pokémon X"))
    wait(pc, lambda: pc.dir(A).exists() and pc.save(A))
    eq((pc.look()["game"][A]["early"], pc.save(A)), ("0", ds.save(A)))
    pc.stop()
    pc.more = {}
    pc.start()
    ds.select(A, B, C)
    ds.save(B, b"nueva en la cuenta")
    ds.ok("sync")
    g = pc.do("sync")["game"][B]
    eq((g["state"], g["early"], pc.save(B)), ("O", "1", ds.save(B)), pc.log())

    # ---- Removing devices. Another computer, this one from a console, and a console from here ----
    ids = lambda v, name: [d[0] for d in v["device"] if d[1] == name]
    v = pc.look()
    old = [d[0] for d in v["device"] if d[1] not in ("Chico", "Majora")]
    assert old, v["device"]
    for i in old: pc.say("remove", i); eq(pc.until("done remove"), "done remove true", pc.log())
    eq(sorted(d[1] for d in pc.look()["device"]), ["Chico", "Majora"])
    (ds.root / "body").write_text(ids(v, "Chico")[0])
    ds.ok("api", "POST", "/v1/remove", str(ds.root / "body"))
    mine = pc.save(A)
    pc.say("sync")
    assert "Tus partidas siguen aquí" in pc.until("notify Sesión cerrada"), pc.log()
    v = pc.look()
    eq((v["device"], (pc.data / "server.txt").exists(), (pc.data / "github.txt").exists(), pc.save(A)), ([], False, False, mine), pc.log())
    pc.join()
    v = pc.do("sync")
    eq((v["game"][A]["state"], pc.save(A)), ("O", mine), pc.log())
    pc.do("remove", ids(v, "Majora")[0])
    eq((ds.run("sync")[0] % 100, (ds.root / "3ds/SaveSync/server.txt").exists(), (ds.root / "3ds/SaveSync/github.txt").exists()), (4, False, False))
    # Leaving from here: nobody has to remove it later. Without a connection it leaves all the same.
    pc.do("disconnect")
    eq([l for l in gh.repos["ana/resume-3ds-saves"].files["index.txt"].decode().split("\n") if l.startswith("d ")], [])
    pc.join()
    gh.before = lambda p: "cut"
    eq((pc.do("disconnect")["device"], (pc.data / "server.txt").exists()), ([], False))
    gh.before = None
    pc.stop()
    own_server()
    new_version(gh)
    print("OK:", passed, "checks")


if __name__ == "__main__":
  try:
    main()
  finally:
    subprocess.run(["pkill", "-f", str(TMP / "bin/")])
    shutil.rmtree(TMP, ignore_errors=True)
