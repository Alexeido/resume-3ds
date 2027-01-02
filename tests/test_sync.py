"""Several simulated consoles (the same C engine the sysmodule has) against the
real server, over the network. Usage: test_sync.py build/simcon"""
import calendar, hashlib, http.client, os, re, shutil, socket, sqlite3, struct, subprocess, sys, tempfile, threading, time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from proxy import Proxy, chunked, make_cert
from urllib.parse import urlencode

SIM = str(Path(sys.argv[1]).resolve())
sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "server"))
import savesync_server as server
SERVER = [sys.executable, str(Path(__file__).resolve().parent.parent / "server/savesync_server.py")]
A, B, C = "0004000000055D00", "000400000011C400", "00040000001B5000"
OK, NOT_PAIRED, OFFLINE, NET, AUTH, PROTO, IO, SRV, CANCEL, SAVE, REDIRECT = range(11)
PEND = 100
TMP = Path(tempfile.mkdtemp(prefix="savesync-test-"))
passed = 0


def eq(got, want, what=""):
    global passed
    assert got == want, f"{what}: {got!r} != {want!r}"
    passed += 1


class Console:
    def __init__(self, name, root=None):
        self.name, self.root = name, root or TMP / name
        self.sd = self.root / "3ds/SaveSync"
        for d in ("state", "req", "backups", "tmp"):
            (self.sd / d).mkdir(parents=True, exist_ok=True)
        (self.root / "saves").mkdir(exist_ok=True)
        (self.root / "secure").mkdir(exist_ok=True)

    def run(self, *args, **env):
        e = {"SIM_ROOT": str(self.root), "PATH": os.environ["PATH"], **{k: str(v) for k, v in env.items()}}
        if "SIM_FAIL" in env: e["SIM_TRACE"] = "1"
        r = subprocess.run([SIM, *args], env=e, capture_output=True, text=True, timeout=60)
        self.out = r.stdout + r.stderr
        assert "Sanitizer" not in self.out and "runtime error" not in self.out, self.out
        glow = [l for l in r.stdout.split("\n") if l.startswith("GLOW")]
        if glow and r.returncode in range(77) and args[0] != "recover": # it got to the end
            assert glow[-1] != "GLOW 1", f"the light stays on: {args} {env} {self.out}"
        return r.returncode

    def sync(self, *a, **env):
        return self.run("sync", *a, **env)

    def pair(self, addr, code):
        eq(self.run("pair", addr, code, self.name), OK, f"pair {self.name} {self.out}")

    def select(self, *tids):
        (self.sd / "games.txt").write_text("".join(t + "\n" for t in tids))

    def selected(self):
        return sorted((self.sd / "games.txt").read_text().split())

    def write(self, tid, files, secure=None):
        shutil.rmtree(self.root / "saves" / tid, ignore_errors=True)
        (self.root / "saves" / tid).mkdir()
        for name, data in files.items():
            p = self.root / "saves" / tid / name
            p.parent.mkdir(parents=True, exist_ok=True)
            p.mkdir() if data is None else p.write_bytes(data)
        s = self.root / "secure" / tid
        s.unlink(missing_ok=True)
        if secure:
            s.write_text(f"{secure:x}")

    def read(self, tid):
        base = self.root / "saves" / tid
        return {str(p.relative_to(base)): None if p.is_dir() else p.read_bytes()
                for p in base.rglob("*") if p.is_file() or not any(p.iterdir())}

    def secure(self, tid):
        s = self.root / "secure" / tid
        return int(s.read_text(), 16) if s.exists() else None

    def state(self, tid):
        p = self.sd / "state" / (tid + ".txt")
        f = p.read_text().split() if p.exists() else None
        return (f[4], int(f[2]), int(f[5])) if f else None  # state, base, cloud

    def ask(self, tid, what):
        (self.sd / "req" / (tid + ".txt")).write_text(what)


def cli(data, *args, stdin=""):
    r = subprocess.run([*SERVER, "--data", str(data), *args], input=stdin, capture_output=True, text=True)
    assert r.returncode == 0, r.stderr
    return r.stdout.strip()


class Srv:
    def __init__(self, data, port=0):
        self.data = data
        self.p = subprocess.Popen([*SERVER, "--data", str(data), "serve", "--host", "127.0.0.1", "--port", str(port),
                                   "--tunnel-port", "0"],
                                  stdout=subprocess.PIPE, stderr=open(TMP / "server.log", "a"), text=True)
        while True:
            line = self.p.stdout.readline()
            assert line, "the server did not start"
            if "Tunel" in line:
                self.tunnel = int(line.rsplit(":", 1)[1])
            if "Escuchando" in line:
                break
        self.port = int(line.rsplit(":", 1)[1])
        self.addr = f"127.0.0.1:{self.port}"

    def stop(self):
        self.p.terminate()
        self.p.wait()


V1 = {"main": b"partida uno" * 1000, "sub/perfil ñ": b"x" * 40000, "sub/vacio": b"", "carpeta vacia": None}
V2 = {"main": b"partida DOS" * 1100, "nuevo": b"y" * 17000}


def scenarios(srv, data):
    code = cli(data, "code", "ana")
    x, y, z = Console("salon"), Console("viaje"), Console("tercera")
    eq(x.sync(), NOT_PAIRED)
    eq(x.run("pair", srv.addr, "ABCD-EFGH-JKLM", "x"), AUTH, "made-up code")
    x.pair("http://" + srv.addr + "/", code.lower())
    eq(y.run("pair", srv.addr, code, "y"), AUTH, "the code works once")
    y.pair(srv.addr, cli(data, "code", "ana"))
    z.pair(srv.addr, cli(data, "code", "ana"))
    eq(x.sync(), OK)

    # Selected without a save, or with the space just prepared and empty: no error and nothing to upload.
    x.select(A); eq(x.sync(), OK, x.out); eq(x.state(A), None)
    x.write(A, {}); eq(x.sync(), OK, x.out); eq(x.state(A), None)

    # Upload from one and download on another that already had a save: it asks first.
    x.select(A); x.write(A, V1, secure=0x1234)
    eq(x.sync(), OK, x.out); eq(x.state(A), ("O", 1, 1))
    eq(y.sync(SIM_NOFORMAT=1, SIM_TRACE=1), OK); eq(y.selected(), [A], "selecting on one selects on all"); eq(y.state(A)[0], "N")
    assert "NEWS 1" in y.out and "LIGHT" not in y.out, y.out
    eq(y.sync(SIM_NOFORMAT=1, SIM_TRACE=1), OK); assert "NEWS" not in y.out, y.out
    # Game installed and never opened: the save is put in place without asking, with the dimensions
    # of the console that uploaded it if known. If it isn't installed, nothing is created.
    eq(z.sync(SIM_MISSING=A), OK); eq(z.state(A)[0], "N"); assert not (z.root / "saves" / A).exists()
    eq(z.sync(SIM_READONLY=1), OK); eq(z.state(A)[0], "N"); assert not (z.root / "saves" / A).exists()
    eq(z.sync(), OK, z.out); eq((z.read(A), z.secure(A)), (V1, 0x1234)); eq(z.state(A), ("O", 1, 1))
    eq((z.root / "format" / A).read_text(), "20 38 0", "no dimensions, some slack")
    (z.root / "format" / A).write_text("5 77 1"); z.write(A, V1, secure=0x1234)
    y.write(A, {"main": b"recien creada"}, secure=0x9)
    eq(y.sync(), OK); eq(y.state(A), ("F", 0, 1)); eq(y.read(A), {"main": b"recien creada"})
    y.ask(A, "cloud 1"); eq(y.sync(), OK, y.out)
    eq(y.read(A), V1); eq(y.secure(A), 0x1234); eq(y.state(A), ("O", 1, 1))
    eq(len(list((y.sd / "backups").iterdir())), 1)
    eq(list((y.sd / "tmp").iterdir()), []); eq(list((y.sd / "req").iterdir()), [])

    # Normal round trip, without asking.
    y.write(A, V2); eq(y.sync(), OK); eq(y.state(A), ("O", 2, 2))
    eq(x.sync(), OK); eq(x.read(A), V2); eq(x.secure(A), None, "without a secure value the local one is removed")
    eq(x.sync(), OK); eq(x.state(A), ("O", 2, 2)); eq(x.out, "", "no changes, does nothing")

    # Both change while offline: conflict, and nobody loses anything.
    x.write(A, {"main": b"de x"}); y.write(A, {"main": b"de y"})
    eq(x.sync(SIM_OFFLINE=1), OFFLINE + PEND)
    eq(x.sync(), OK); eq(y.sync(), OK); eq(y.state(A), ("C", 2, 3)); eq(y.read(A), {"main": b"de y"})
    y.ask(A, "local 2"); eq(y.sync(), OK); eq(y.state(A)[0], "C", "answer to a version that is no longer the latest")
    y.ask(A, "local 3"); eq(y.sync(), OK); eq(y.state(A), ("O", 4, 4))
    eq(x.sync(), OK); eq(x.read(A), {"main": b"de y"})

    # Undo: what was there before the download comes back and is uploaded as a new version.
    x.ask(A, "undo"); eq(x.sync(), OK, x.out); eq(x.read(A), {"main": b"de x"}); eq(x.state(A), ("O", 5, 5))
    eq(y.sync(), OK); eq(y.read(A), {"main": b"de x"})

    # A game that empties its save doesn't wipe out the cloud one.
    y.write(A, {}); eq(y.sync(), OK); eq(y.state(A), ("C", 5, 5))
    y.ask(A, "cloud 5"); eq(y.sync(), OK); eq(y.read(A), {"main": b"de x"})

    # Game open: hands off. Afterwards, yes.
    x.write(A, V1); eq(x.sync(), OK)
    eq(y.sync(SIM_READONLY=1), OK); eq(y.state(A)[0], "D"); eq(y.read(A), {"main": b"de x"})
    eq(y.sync(SIM_BUSY=A), CANCEL + PEND); eq(y.read(A), {"main": b"de x"})
    eq(y.sync(), OK); eq(y.read(A), V1)

    # Empty and never synced: downloads without asking, even if told to keep the local one.
    for ask in (None, "local"):
        shutil.rmtree(z.root / "saves" / A, ignore_errors=True); shutil.rmtree(z.sd / "state", ignore_errors=True); (z.sd / "state").mkdir()
        eq(z.sync(SIM_NOFORMAT=1), OK); eq(z.state(A)[0], "N"); z.write(A, {})
        v = z.state(A)[2]
        if ask: z.ask(A, f"local {v}")
        eq(z.sync(), OK, z.out); eq(z.read(A), V1); eq(z.state(A), ("O", v, v)); eq(list((z.sd / "req").iterdir()), [])

    # Game list.
    y.select(A, B); eq(y.sync(), OK); eq(x.sync(), OK); eq(x.selected(), sorted([A, B]))
    x.select(B); eq(x.sync(), OK); eq(y.sync(), OK); eq(y.selected(), [B], "deselecting reaches all of them")
    (x.sd / "games.txt").unlink(); eq(x.sync(), OK); eq(x.selected(), [B], "losing the list does not deselect")
    many = [f"00040000{0x100 * i:08X}" for i in range(1, 251)]
    x.select(B, *many); eq(x.sync(), OK, x.out); eq(y.sync(), OK); eq(len(y.selected()), 251)
    x.select(A, B); eq(x.sync(), OK); eq(y.sync(), OK); eq(y.selected(), sorted([A, B]))

    # Server restart and a 5 MB save.
    big = {"f": os.urandom(5_000_000)}
    port = srv.port
    x.write(B, big); srv.stop()
    eq(x.sync(), NET + PEND, "server down")
    srv = Srv(data, port); eq(x.sync(), OK)
    y.write(B, {"f": b"0"}); y.sync(); y.ask(B, "cloud 1"); eq(y.sync(), OK); eq(y.read(B), big)

    # Another user sees nothing of this account.
    cli(data, "adduser", "otro", stdin="contrasena2\n")
    o = Console("otro"); o.pair(srv.addr, cli(data, "code", "otro"))
    o.select(A); o.write(A, {"main": b"otro"}); eq(o.sync(), OK); eq(o.state(A), ("O", 1, 1)); eq(o.selected(), [A])
    # And pairing a console with another account doesn't reuse the previous one's versions.
    x.pair(srv.addr, cli(data, "code", "otro")); eq(x.sync(), OK); eq(x.state(A), ("C", 0, 1))
    return srv, x, y, z


def faults(srv, data):
    """Power cut and failure on every write of a download, with the save lacking an atomic commit."""
    new, old = V2, V1
    src, dst = Console("origen"), Console("destino")
    cli(data, "adduser", "fallos", stdin="contrasena3\n")
    src.pair(srv.addr, cli(data, "code", "fallos")); dst.pair(srv.addr, cli(data, "code", "fallos"))
    src.select(C); src.write(C, old, 1); eq(src.sync(), OK); dst.write(C, old, 1); eq(dst.sync(), OK)
    src.write(C, new, 2); eq(src.sync(), OK)
    probe = TMP / "probe"; shutil.copytree(dst.root, probe)
    p = Console("probe", probe); eq(p.sync(SIM_COUNT=TMP / "n"), OK); eq(p.read(C), new)
    n = int((TMP / "n").read_text())
    assert n > 20, n

    def one(job):
        kind, i = job
        root = TMP / f"{kind}{i}"
        shutil.copytree(dst.root, root)
        c = Console(root.name, root)
        r = c.sync(**{kind: i})
        if kind == "SIM_CRASH":
            assert r == 77, (i, r, c.out)
            # Before it can be played it gets repaired, even without a network.
            c.sync(SIM_OFFLINE=1)
        else:  # the console is still on: the process itself has to leave it whole
            if (c.sd / "restore.txt").exists():
                c.run("recover")
        got = (c.read(C), c.secure(C))
        assert got in ((old, 1), (new, 2)), f"{kind} {i}: mixed save {list(got[0])} {got[1]}\n{c.out}"
        c.sync()
        if c.state(C)[0] == "C":  # the state was lost: it asks, but doesn't choose on its own
            c.ask(C, "cloud 2"); c.sync()
        assert (c.read(C), c.secure(C)) == (new, 2), f"{kind} {i}: {c.state(C)} {c.out}"
        assert c.state(C) == ("O", 2, 2), (kind, i, c.state(C))
        shutil.rmtree(root)
        return 1

    jobs = [(k, i) for k in ("SIM_CRASH", "SIM_FAIL") for i in range(1, n + 1)]
    with ThreadPoolExecutor(4) as ex:
        eq(sum(ex.map(one, jobs)), len(jobs))
    eq(src.sync(), OK); eq(src.state(C), ("O", 2, 2), "no failure uploaded anything")

    # The same while creating the save on a console where the game has never been opened.
    (src.root / "format").mkdir(exist_ok=True); (src.root / "format" / C).write_text("5 77 1")
    src.write(C, {**new, "mas": b"z" * 9000}, 3); eq(src.sync(), OK); want = (src.read(C), 3)
    shutil.rmtree(dst.root / "saves" / C); shutil.rmtree(dst.sd / "state"); (dst.sd / "state").mkdir()
    probe = TMP / "probe2"; shutil.copytree(dst.root, probe)
    p = Console("probe2", probe); eq(p.sync(SIM_COUNT=TMP / "n"), OK, p.out); eq((p.read(C), p.secure(C)), want)
    eq((probe / "format" / C).read_text(), "5 77 1", "the dimensions travel with the save")
    n = int((TMP / "n").read_text())

    def born(job):
        kind, i = job
        root = TMP / f"nace{kind}{i}"
        shutil.copytree(dst.root, root)
        c = Console(root.name, root)
        c.sync(**{kind: i})
        for _ in range(2):
            c.sync()
        assert (c.read(C), c.secure(C)) == want and c.state(C) == ("O", 3, 3), f"{kind} {i}: {c.state(C)} {c.out}"
        shutil.rmtree(root)
        return 1

    more = [(k, i) for k in ("SIM_CRASH", "SIM_FAIL") for i in range(1, n + 1)]
    with ThreadPoolExecutor(4) as ex:
        eq(sum(ex.map(born, more)), len(more))
    eq(src.sync(), OK); eq(src.state(C), ("O", 3, 3), "no failure uploaded anything")
    return len(jobs) + len(more)


TP, ALTTP = "000400000D051000", "0004000005A13E00"


def folders(srv, data):
    """Ports that save in a folder of the SD card, where the game's data also is."""
    cli(data, "adduser", "ports", stdin="contrasena9\n")
    a, b, c = Console("port-a"), Console("port-b"), Console("port-c")
    for q in (a, b, c): q.pair(srv.addr, cli(data, "code", "ports"))
    gci, junk = "EUR/Card A/01-GZ2P-gczelda2.gci", {"data.twilight": os.urandom(5000), "EUR/Card A/01-GZ2P-gczelda2.gci.backup": b"vieja", "log.txt": b"log"}

    def put(q, base, files):
        for n, d in files.items():
            p = q.root / "3ds" / base / n; p.parent.mkdir(parents=True, exist_ok=True); p.write_bytes(d)

    def get(q, base):
        return {str(p.relative_to(q.root / "3ds" / base)): p.read_bytes() for p in (q.root / "3ds" / base).rglob("*") if p.is_file()}

    a.select(TP, ALTTP)
    eq(a.sync(), OK, a.out); eq(a.state(TP), None); assert not (a.root / "3ds/zeldatp").exists()
    put(a, "zeldatp", junk); eq(a.sync(), OK); eq(a.state(TP), None, "the game's data alone is not a save")
    put(a, "zeldatp", {gci: b"uno" * 5000}); put(a, "Zelda 3DS", {"zelda3.ini": b"ini", "saves/ref/1.sav": b"ref", "saves/us/sram.dat": b"s" * 8192, "saves/us/randomizer/k/seed.ini": b"k"})
    eq(a.sync(), OK, a.out); eq(a.state(TP), ("O", 1, 1)); eq(a.state(ALTTP), ("O", 1, 1))
    # What is next to it changes: nothing to do.
    put(a, "zeldatp", {"log.txt": b"otro", "USA/Card A/x": b""}); eq(a.sync(), OK); eq(a.state(TP), ("O", 1, 1))
    # Another console: without the game nothing is made; with it, the save arrives before opening it.
    eq(b.sync(SIM_MISSING=TP), OK, b.out); eq(b.state(TP)[0], "N"); assert not (b.root / "3ds/zeldatp").exists()
    eq(get(b, "Zelda 3DS"), {"saves/us/sram.dat": b"s" * 8192, "saves/us/randomizer/k/seed.ini": b"k"})
    eq(b.sync(), OK, b.out); eq(get(b, "zeldatp"), {gci: b"uno" * 5000}); eq(b.state(TP), ("O", 1, 1))
    # Another one with the game's data ready, but never played.
    put(c, "zeldatp", junk); put(c, "Zelda 3DS", {"zelda3.ini": b"suyo", "saves/ref/1.sav": b"suyo"})
    eq(c.sync(SIM_BUSY=TP), CANCEL + PEND); eq(get(c, "zeldatp"), junk)
    eq(c.sync(), OK, c.out); eq(get(c, "zeldatp"), {**junk, gci: b"uno" * 5000})
    eq(get(c, "Zelda 3DS"), {"zelda3.ini": b"suyo", "saves/ref/1.sav": b"suyo", "saves/us/sram.dat": b"s" * 8192, "saves/us/randomizer/k/seed.ini": b"k"})
    # Played there: a file less, a file more. And back, without asking.
    (c.root / "3ds/Zelda 3DS/saves/us/randomizer/k/seed.ini").unlink(); put(c, "Zelda 3DS", {"saves/us/save0.sav": b"0" * 300}); put(c, "zeldatp", {gci: b"dos" * 5000})
    eq(c.sync(), OK); eq(a.sync(), OK, a.out); eq(a.state(TP), ("O", 2, 2))
    eq(get(a, "Zelda 3DS"), {"zelda3.ini": b"ini", "saves/ref/1.sav": b"ref", "saves/us/sram.dat": b"s" * 8192, "saves/us/save0.sav": b"0" * 300})
    a.ask(TP, "undo"); eq(a.sync(), OK, a.out); eq(get(a, "zeldatp")[gci], b"uno" * 5000); eq(a.state(TP), ("O", 3, 3))
    # The save disappears: it isn't erased from the cloud.
    eq(c.sync(), OK); (c.root / "3ds/zeldatp" / gci).unlink(); eq(c.sync(), OK); eq(c.state(TP), ("C", 3, 3))
    c.ask(TP, "cloud 3"); eq(c.sync(), OK); eq(get(c, "zeldatp"), {**junk, gci: b"uno" * 5000})

    # A package that carries something else is not written, not even in part.
    def pack(tid, files):
        out, dig = b"SSPK" + struct.pack("<IQIIQ", 1, int(tid, 16), 0, 0, 0), 0
        for n, d in files:
            e = struct.pack("<BBHI", 1, 0, 2 * len(n), len(d)) + n.encode("utf-16-le") + d
            out += e; dig ^= int.from_bytes(hashlib.sha256(e).digest(), "big")
        return out + bytes(8), f"{dig:064x}"
    for n in ("/data.twilight", "/EUR/Card A/../../data.twilight", "/USA", "/../SaveSync/games.txt"):
        body, dig = pack(TP, [("/" + gci, b"tres"), (n, b"malo")])
        (TMP / "malo").write_bytes(body)
        v = a.state(TP)[1]
        a.run("api", "POST", f"/v1/save/{TP}?parent={v}&digest={dig}", str(TMP / "malo")); assert "200" in a.out, a.out
        was = get(a, "zeldatp"); assert a.sync() != OK; eq(get(a, "zeldatp"), was, n)
        a.ask(TP, f"local {v + 1}"); eq(a.sync(), OK, a.out)
    eq(c.sync(), OK)

    # A power cut or a failure on every write of a download: always one save or the other, and the rest as it was.
    put(a, "Zelda 3DS", {"saves/us/sram.dat": b"z" * 9000, "saves/eu/sram.dat": b"e" * 70000}); eq(a.sync(), OK)
    keep = lambda q: {n: d for n, d in get(q, "Zelda 3DS").items() if not n.startswith("saves/") or "/ref/" in n}
    part = lambda q: {n: d for n, d in get(q, "Zelda 3DS").items() if n not in keep(q)}
    old, rest, new = part(c), keep(c), part(a)
    assert old != new and rest == {"zelda3.ini": b"suyo", "saves/ref/1.sav": b"suyo"}
    probe = TMP / "probe-port"; shutil.copytree(c.root, probe); p = Console("probe-port", probe)
    eq(p.sync(SIM_COUNT=TMP / "np"), OK); eq((part(p), keep(p)), (new, rest))
    n = int((TMP / "np").read_text()); assert n > 20, n

    def one(job):
        kind, i = job
        root = TMP / f"port-{kind}{i}"; shutil.copytree(c.root, root); q = Console(root.name, root)
        r = q.sync(**{kind: i})
        if kind == "SIM_CRASH": assert r == 77, (i, r, q.out); q.sync(SIM_OFFLINE=1)
        elif (q.sd / "restore.txt").exists(): q.run("recover")
        assert part(q) in (old, new) and keep(q) == rest, (kind, i, part(q).keys(), q.out)
        q.sync()
        if q.state(ALTTP)[0] == "C": q.ask(ALTTP, f"cloud {q.state(ALTTP)[2]}"); q.sync()
        assert (part(q), keep(q)) == (new, rest), (kind, i, q.state(ALTTP), q.out)
        shutil.rmtree(root)
        return 1
    with ThreadPoolExecutor(4) as ex:
        jobs = [(k, i) for k in ("SIM_CRASH", "SIM_FAIL") for i in range(1, n + 1)]
        eq(sum(ex.map(one, jobs)), len(jobs))
    return len(jobs)


def via(c, port, scheme="http"):
    """The server address changes without pairing again."""
    f = (c.sd / "server.txt").read_text().split(" ")
    f[1:4] = [scheme, "127.0.0.1", str(port)]
    (c.sd / "server.txt").write_text(" ".join(f))


def attacker(srv, y):
    """A middleman that changes bytes: the console must not accept anything altered."""
    before, results, memory = y.read(B), [], {}

    def tamper(mode):
        def change(path, head, body):
            if path != "/v1/sync":
                return head + body
            if mode == "body":
                body = body[:-6] + bytes([body[-6] ^ 1]) + body[-5:]
            elif mode == "status":
                head = head.replace(b" 200 ", b" 409 ", 1)
            elif mode == "cut":
                return (head + body)[:-10]
            elif mode == "replay":
                head, body = memory.setdefault("sync", (head, body))
            elif mode == "redirect":
                return b"HTTP/1.1 301 Moved\r\nLocation: https://x/\r\nContent-Length: 0\r\n\r\n"
            elif mode == "down":
                return b"HTTP/1.1 530 x\r\nContent-Length: 4\r\n\r\n1033"
            return head + body
        return change

    for mode in ("body", "status", "cut", "replay", "redirect", "down"):
        px = Proxy(srv.port, tamper(mode), one_shot=mode == "cut")
        via(y, px.port)
        got = y.sync() % 100
        if mode == "replay":
            eq(got, OK); got = y.sync() % 100
        results.append(got); px.close()
    eq(results, [PROTO, PROTO, NET, PROTO, REDIRECT, NET], "tampering")
    eq(y.read(B), before)
    via(y, srv.port)
    # Wrong key: the server rejects it.
    good = (y.sd / "server.txt").read_text()
    bad = good.strip()[:-1] + ("0" if good.strip()[-1] != "0" else "1")
    (y.sd / "server.txt").write_text(bad + "\n"); eq(y.sync() % 100, AUTH)
    (y.sd / "server.txt").write_text(good); eq(y.sync(), OK)


def tunnel(srv, data):
    """As through Cloudflare: TLS, chunked responses and connections that get closed."""
    certs = [make_cert(TMP, "ec"), make_cert(TMP, "rsa")]
    cli(data, "adduser", "tunel", stdin="contrasena4\n")
    a, b = Console("tunel-a"), Console("tunel-b")
    ec, rsa = Proxy(srv.tunnel, chunked, certs[0]), Proxy(srv.tunnel, None, certs[1], one_shot=True)
    a.pair(f"https://127.0.0.1:{ec.port}/", cli(data, "code", "tunel"))
    b.pair(f"https://127.0.0.1:{rsa.port}", cli(data, "code", "tunel"))
    big = {"main": os.urandom(900_000), "b": b"z" * 50_000}
    a.select(C); a.write(C, big, 7)
    before = ec.connections
    eq(a.sync(), OK, a.out); eq(a.state(C), ("O", 1, 1)); eq(ec.connections - before, 1, "a single connection")
    b.write(C, V1); b.sync(); b.ask(C, "cloud 1"); eq(b.sync(), OK, b.out); eq((b.read(C), b.secure(C)), (big, 7))
    b.write(C, V2); eq(b.sync(), OK, b.out); eq(a.sync(), OK, a.out); eq(a.read(C), V2)
    via(a, ec.port, "http"); eq(a.sync() % 100, NET, "http against an https port")
    via(a, srv.port); eq(a.sync(), OK, "changing the address does not lose the identity")
    # Second pass without opening any game: the saves aren't read again.
    eq(a.sync(SIM_TRACE=1), OK); once = a.out.count("READ")
    eq(a.sync(SIM_TRACE=1, SIM_AGAIN=1), OK); eq((once, a.out.count("READ")), (1, 1))
    ec.close(); rsa.close()
    return a, b


def history(srv, data, a, b):
    """Go back to a previous save from the console, and pin it so that it doesn't expire."""
    def api(c, method, path):
        eq(c.run("api", method, path), OK, c.out)
        status, _, body = c.out.partition("\n")
        return int(status), body
    st, text = api(a, "GET", f"/v1/history/{C}")
    lines = [l.split() for l in text.split("\n")]
    eq((st, [l[0] for l in lines[:-1]], lines[-2]), (200, ["2", "1", "end"], ["end"]))
    eq([bytes.fromhex(l[4]).decode() for l in lines[:2]], ["tunel-b", "tunel-a"])
    eq(api(a, "POST", f"/v1/pin/{C}/1?on=1")[0], 200)
    eq(api(a, "POST", f"/v1/restore/{C}/1?parent=1")[0], 409, "the list was out of date")
    eq(api(a, "POST", f"/v1/restore/{C}/2?parent=2")[0], 400, "it is already the current one")
    # With changes not uploaded on the console: they stay in the backup on the SD card.
    a.write(C, {"main": b"sin subir"})
    eq(api(a, "POST", f"/v1/restore/{C}/1?parent=2"), (200, "3\n"))
    a.ask(C, "cloud 3"); eq(a.sync(), OK, a.out); eq(len(a.read(C)["main"]), 900_000); eq(a.secure(C), 7)
    a.ask(C, "undo"); eq(a.sync(), OK, a.out); eq(a.read(C), {"main": b"sin subir"}); eq(a.state(C), ("O", 4, 4))
    eq(b.run("recover"), OK); via(b, srv.port); eq(b.sync(), OK, b.out); eq(b.read(C), {"main": b"sin subir"})
    for i in range(32):
        a.write(C, {"main": b"%d" % i}); eq(a.sync(), OK)
    got = [l.split() for l in api(a, "GET", f"/v1/history/{C}")[1].split("\n")[:-2]]
    eq([int(l[0]) for l in got], [*range(36, 6, -1), 1], "30 ultimas y la fijada")
    eq(got[-1][3], "1")
    eq(len(list((data / "saves").glob(f"*/{C}/*.sspk"))) >= 31, True)
    eq(api(b, "GET", "/v1/whoami"), (200, f"{b'tunel'.hex()} {b'tunel-b'.hex()}\n"))


def account(srv, data, a, b):
    """What the app knows about the account: consoles with a picture, others' games, icons and dates."""
    def api(c, method, path, body=b""):
        f = TMP / "cuerpo"; f.write_bytes(body)
        r = subprocess.run([SIM, "api", method, path, f], env={**os.environ, "SIM_ROOT": str(c.root)}, capture_output=True, timeout=30)
        eq(r.returncode, OK); st, _, out = r.stdout.partition(b"\n")
        return int(st), out
    hx = lambda t: t.encode().hex()
    M, N = "0004000000125500", "0004000000055D00"
    eq(api(a, "POST", "/v1/me", f"{hx('Majora de Ana')} new3dsxl-majora".encode())[0], 200)
    eq(api(b, "POST", "/v1/me", f"{hx('Azul')} new2dsxl-turquesa".encode())[0], 200)
    for bad in (b"zz new3ds", b"616e61 <svg>", b"616e61", b""):
        eq(api(a, "POST", "/v1/me", bad)[0], 400)
    # a has Majora installed and not selected; b sees it, although it doesn't have it.
    eq(api(a, "POST", "/v1/library", f"{M} 1 {hx('Majora')}\n{C} 1 {hx('Juego C')}\n".encode())[0], 200)
    eq(api(b, "POST", "/v1/library", f"{N} 0 {hx('Pokémon X')}\n".encode())[0], 200)
    eq(api(b, "POST", "/v1/library", b"0004001000021000 1 61\n")[0], 400)
    icon = lambda t, k: struct.pack("<Q", int(t, 16)) + bytes([k, k + 1]) * 2304
    eq(api(a, "POST", "/v1/icons", icon(M, 1) + icon(C, 9))[0], 200)
    eq(api(a, "POST", "/v1/icons", icon(M, 1)[:-1])[0], 400)
    eq(api(a, "POST", "/v1/icons", icon("0004000000999900", 1))[0], 400, "icon of a game nobody has")
    eq(api(b, "POST", "/v1/icons/get", f"{M} {N} {C}".encode()), (200, icon(M, 1) + icon(C, 9)))
    lines = [l.split() for l in api(b, "GET", "/v1/overview")[1].decode().split("\n")]
    eq(lines[-2], ["end"]); eq([len(l) for l in lines if l and l[0] in "dg"], [6, 6, 13, 13, 13])
    eq([(l[2], l[3]) for l in lines if l and l[0] == "d"], [(hx("Majora de Ana"), "new3dsxl-majora"), (hx("Azul"), "new2dsxl-turquesa")])
    g = {l[1]: l[2:] for l in lines if l and l[0] == "g"}
    eq((g[M][0], g[M][1], g[M][2], g[M][9], g[M][10]), ("0", "1", "0", "0", hx("Majora")))
    eq((g[N][1], g[N][9], g[C][0], g[C][8]), ("0", "1", "1", "new3dsxl-majora"))
    # b selects it without having it; a uploads it with the save's date.
    b.select(C, M); eq(b.sync(), OK, b.out)
    a.write(M, {"main": b"tres dias"}); eq(a.sync(SIM_TIME=1790000000), OK, a.out); eq(a.state(M), ("O", 1, 1))
    lines = [l.split() for l in api(b, "GET", "/v1/overview")[1].decode().split("\n")]
    g = {l[1]: l[2:] for l in lines if l and l[0] == "g"}
    eq((g[M][0], g[M][2], abs(int(g[M][4]) - server.local(1790000000)) < 5, g[M][8]), ("1", "1", True, "new3dsxl-majora"))
    h = api(b, "GET", f"/v1/history/{M}")[1].decode().split()
    eq((h[5], h[6]), ("new3dsxl-majora", g[M][4]))
    # First time on b: choose right away, without going through the conflict first.
    b.write(M, {"main": b"vieja de b"}); b.ask(M, "cloud 1"); eq(b.sync(SIM_TRACE=1), OK, b.out)
    eq(b.read(M), {"main": b"tres dias"}); assert "LIGHT" in b.out and "NEWS" not in b.out, b.out
    b.write(M, {"main": b"principal"}); eq(b.sync(), OK); eq(a.sync(), OK, a.out); eq(a.read(M), {"main": b"principal"})
    # Upload and download: light and no notification. No changes, nothing. Conflict: one notification, only once.
    def glow(c): return [l for l in c.out.split("\n") if l.startswith("GLOW")]
    def seen(c):
        eq(c.sync(SIM_TRACE=1), OK, c.out)
        eq(glow(c), ["GLOW 1", "GLOW 2"] if "LIGHT" in c.out else []) # on while it lasts, and a pulse at the end
        return [l for l in c.out.split("\n") if l.startswith(("LIGHT", "NEWS"))]
    a.write(M, {"main": b"luz"}); eq(seen(a), ["LIGHT"]); eq(seen(a), []); eq(seen(b), ["LIGHT"]); eq(seen(b), [])
    a.write(M, {"main": b"una"}); b.write(M, {"main": b"otra"}); eq(seen(a), ["LIGHT"])
    eq(seen(b), ["NEWS 0"]); eq(b.state(M)[0], "C"); eq(seen(b), [])
    b.ask(M, f"cloud {b.state(M)[2]}"); eq(seen(b), ["LIGHT"]); eq(b.read(M), {"main": b"una"})
    # One that keeps failing is skipped while nothing changes: it stays pending, and nothing of it goes up. Asked for by name, it does.
    v = api(b, "GET", "/v1/overview")[1].decode(); v = [l.split() for l in v.split("\n") if l.startswith("g " + M)][0][4]
    a.write(M, {"main": b"cansada"}); eq(a.sync(SIM_TRACE=1, SIM_TIRED=f"{M}:{v}") >= 100, True, a.out); eq((glow(a), a.state(M)[0] != "C"), ([], True), a.out)
    eq(seen(a), ["LIGHT"]); eq(seen(b), ["LIGHT"]); eq(b.read(M), {"main": b"cansada"})
    # Each console on whatever date it likes: what is stored is when it really happened, and each one
    # sees it in its own time. A console from before 0.3 doesn't say what time it has: the server's zone.
    def dates(clock):
        now = int(time.time()) + clock
        o = [l.split() for l in api(b, "GET", f"/v1/overview?now={now}")[1].decode().split("\n") if l.startswith("g " + M)][0]
        h = api(b, "GET", f"/v1/history/{M}?now={now}")[1].decode().split()
        assert all(abs(int(x) - int(y)) <= 2 for x, y in ((o[5], h[1]), (o[6], h[6]))), (o, h)  # two requests: a second may pass
        return int(o[5]) - clock, int(o[6]) - clock
    near = lambda got, want: eq(abs(got - want) < 30, True, (got, want))
    for off, ago in ((3 * 365 * 86400 + 777, 5000), (-20 * 365 * 86400, 90000), (3600, 0)):
        a.write(M, {"main": b"a %d" % off}); eq(a.sync(SIM_CLOCK=off, SIM_AGO=ago), OK, a.out)
        for clock in (0, 7200, 12345, -25 * 365 * 86400):
            made, saved = dates(clock); near(made, time.time()); near(saved, time.time() - ago)
    a.write(M, {"main": b"sin fecha"}); eq(a.sync(SIM_CLOCK=5000), OK, a.out); eq(dates(0)[1], 0, "unknown stays unknown")
    # The file keeps an old date: when it was last played counts, unless the file is newer.
    now = int(time.time())
    a.write(M, {"main": b"jugada"}); eq(a.sync(SIM_TIME=now - 90000, SIM_PLAYED=now - 60), OK, a.out); assert abs(dates(0)[1] - (now - 60)) <= 3, dates(0)
    a.write(M, {"main": b"copiada"}); eq(a.sync(SIM_TIME=now - 30, SIM_PLAYED=now - 60), OK, a.out); assert abs(dates(0)[1] - (now - 30)) <= 3, dates(0)


def live(srv, data, a, b):
    """The save of the game being played: only read, and only uploaded if nothing else is going on."""
    SAME, UP, LATER, MOVING, NOREAD = range(5)
    T = "0004000000077700"
    def now(c, want, r=OK, *how, **env):
        eq(c.run("live", T, *how, SIM_READONLY=1, SIM_TRACE=1, **env), r, c.out); eq(int(re.search(r"LIVE (\d)", c.out)[1]), want, c.out)
        eq(list((c.sd / "tmp").iterdir()), []); return c.out
    a.select(*a.selected(), T); a.write(T, {"main": b"uno", "d/x": b"2"}); eq(a.sync(), OK, a.out); b.select(*b.selected(), T); eq(b.sync(), OK, b.out)
    now(a, SAME); a.write(T, {"main": b"dos", "d/x": b"2"})
    assert "LIGHT" in now(a, UP); eq(a.state(T), ("O", 2, 2)); assert "READ" in now(a, SAME)
    eq(a.sync(SIM_TRACE=1), OK); assert "LIGHT" not in a.out, a.out  # on closing there is nothing left to do
    eq(b.sync(), OK, b.out); eq(b.read(T), {"main": b"dos", "d/x": b"2"})
    # The game saves while it is being read: it isn't uploaded until it reads the same twice.
    a.write(T, {"main": b"dos y medio"}); now(a, MOVING, SIM_MOVING=1); eq(a.state(T), ("O", 2, 2)); now(a, UP); eq(b.sync(), OK, b.out)
    eq(b.read(T), {"main": b"dos y medio+"}); a.write(T, {"main": b"con la tapa cerrada"}); eq(now(a, UP, OK, "paused").count("READ"), 1)
    # Nothing to connect to, or it can't be read: nothing changes, and it goes up later.
    a.write(T, {"main": b"tres"}); before = a.state(T)
    now(a, LATER, OFFLINE, SIM_OFFLINE=1); now(a, NOREAD, CANCEL, SIM_BUSY=T); eq(a.state(T), before); now(a, UP)
    # The other console got ahead, or the game has emptied it: that is for when it closes.
    eq(b.sync(), OK, b.out); b.write(T, {"main": b"otra"}); eq(b.sync(), OK, b.out); before = a.state(T)
    a.write(T, {"main": b"cuatro"}); assert "NEWS" not in now(a, LATER); eq(a.state(T), before); eq(a.read(T), {"main": b"cuatro"})
    a.sync(); eq(a.state(T)[0], "C"); a.ask(T, f"local {a.state(T)[2]}"); eq(a.sync(), OK, a.out)
    a.write(T, {}); now(a, LATER); a.write(T, {"main": b"cinco"}); now(a, UP); eq(b.sync(), OK, b.out); eq(b.read(T), {"main": b"cinco"})
    # First time ever, and a power cut at each write: on the next boot it is sorted out without asking.
    N = "0004000000077800"; a.select(*a.selected(), N); a.write(N, {"main": b"nueva"}); T = N; now(a, UP); eq(a.state(N), ("O", 1, 1))
    for n in range(1, 60):
        a.write(N, {"main": b"corte %d" % n}); r = a.run("live", N, SIM_READONLY=1, SIM_CRASH=n)
        eq(a.sync(), OK, a.out); eq(a.state(N)[0], "O"); eq(a.read(N), {"main": b"corte %d" % n})
        if r == OK: break
    assert 3 < n < 59, n
    eq(b.sync(), OK, b.out); eq(b.read(T), {"main": b"corte %d" % n}) if (b.root / "saves" / T).exists() else None


def comeback(srv, data):
    """The SD card died: the same console comes back empty, says who it was and gets everything back."""
    cli(data, "adduser", "sola", stdin="contrasena5\n")
    def join(name):
        c = Console(name); c.pair(srv.addr, cli(data, "code", "sola")); return c
    def api(c, method, path, body=b"", want=200):
        f = TMP / "cuerpo"; f.write_bytes(body)
        r = subprocess.run([SIM, "api", method, path, f], env={**os.environ, "SIM_ROOT": str(c.root)}, capture_output=True, timeout=30)
        eq(r.returncode, OK); st, _, out = r.stdout.partition(b"\n"); eq(int(st), want, (path, out)); return out.decode()
    ident = lambda c: (c.sd / "server.txt").read_text().split()[4]
    def view(c):
        rows = [l.split() for l in api(c, "GET", "/v1/overview").split("\n")]
        return [l[1:] for l in rows if l and l[0] == "d"], {l[1]: l[2:] for l in rows if l and l[0] == "g"}
    hx, hw = (lambda t: t.encode().hex()), b"00112233aabbccdd"
    old, other = join("vieja"), join("otra-mas")
    api(old, "POST", "/v1/me", f"{hx('Majora')} new3dsxl-majora".encode()); api(old, "POST", "/v1/hw", hw)
    api(old, "POST", "/v1/library", f"{A} 1 {hx('Zelda')}\n{B} 1 {hx('Mario')}\n".encode())
    for bad in (b"", b"xx", hw + b"0", hw.upper()): api(old, "POST", "/v1/hw", bad, 400)
    old.select(A, B); old.write(A, V1, secure=0x77); old.write(B, {"main": b"mario"}); eq(old.sync(), OK, old.out)
    # A new card: it pairs again, and the fingerprint tells which one it was.
    new = join("vuelta"); d, g = view(new)
    eq([(i[0], i[4]) for i in d], [(ident(old), hw.decode()), (ident(other), "-"), (ident(new), "-")])
    for bad in (b"", ident(new).encode() + b"0"): api(new, "POST", "/v1/adopt", bad, 400)
    api(new, "POST", "/v1/adopt", ident(new).encode(), 409); api(new, "POST", "/v1/adopt", b"0123456789abcdef", 409)
    api(new, "POST", "/v1/adopt", ident(old).encode()); api(new, "POST", "/v1/adopt", ident(old).encode())  # the answer got lost
    api(other, "POST", "/v1/adopt", ident(old).encode(), 409)
    d, g = view(new); eq({(i[0], bytes.fromhex(i[1]).decode(), i[2]) for i in d}, {(ident(new), "Majora", "new3dsxl-majora"), (ident(other), "otra-mas", "-")})
    eq((g[A][0], g[A][6], g[A][8], g[A][9]), ("1", ident(new), "new3dsxl-majora", "-"), "its saves are still its own")
    # Its saves come down on their own, even with the games never opened on the new card.
    eq(new.sync(), OK, new.out); eq(new.selected(), sorted([A, B])); eq((new.read(A), new.secure(A), new.read(B)), (V1, 0x77, {"main": b"mario"}))
    new.write(A, V2); eq(new.sync(), OK, new.out); eq(new.state(A), ("O", 2, 2))
    # The old entry can no longer save anything, and nothing of what it had is touched.
    old.write(A, {"main": b"tarde"}); eq(old.sync() % 100, AUTH); eq(old.read(A), {"main": b"tarde"}); eq(new.sync(), OK); eq(new.read(A), V2)
    # One is removed from another console: its key no longer works, and its save and the others' stay.
    for bad in (b"", b"xx", ident(new).encode() + b"0"): api(new, "POST", "/v1/remove", bad, 400)
    gone = join("perdida"); gone.ok() if hasattr(gone, "ok") else eq(gone.sync(), OK, gone.out); n = len(view(new)[0])
    api(new, "POST", "/v1/remove", ident(gone).encode()); api(new, "POST", "/v1/remove", ident(gone).encode()); eq(len(view(new)[0]), n - 1)
    before = gone.read(A); eq(gone.sync() % 100, AUTH); eq(gone.read(A), before); eq(new.sync(), OK, new.out)
    # It can also leave by itself. Another user's consoles can't be removed or taken.
    last = join("adios"); api(last, "POST", "/v1/remove", ident(last).encode()); eq((len(view(new)[0]), last.sync() % 100), (n - 1, AUTH))
    api(new, "POST", "/v1/remove", ident(Console("salon")).encode()); eq(Console("salon").sync() % 100 != AUTH, True)
    api(new, "POST", "/v1/adopt", ident(Console("salon")).encode(), 409)


def upgrade(srv, data, a, b):
    """A database from the previous version is still valid."""
    srv.stop()
    db = sqlite3.connect(data / "savesync.db")
    for t, cols in (("versions", ("dev_id", "design")), ("devices", ("design", "hw", "prev"))):
        for c in cols:
            db.execute(f"ALTER TABLE {t} DROP COLUMN {c}")
    old = db.execute("SELECT rowid, saved FROM versions WHERE saved>0").fetchall(); assert old
    local = lambda t: calendar.timegm(time.localtime(t))
    for summer in (1782900000, 1798700000): db.execute("UPDATE versions SET saved=? WHERE rowid=?", (local(summer), old[summer > 1790000000][0]))
    db.execute("PRAGMA user_version=0"); db.execute("DROP TABLE library"); db.execute("DROP TABLE icons")
    before = db.execute("SELECT COUNT(*) FROM versions").fetchone()
    db.commit(); db.close()
    srv = Srv(data, srv.port)
    db = sqlite3.connect(data / "savesync.db")  # save dates, which used to be in local time, now in real time
    eq([db.execute("SELECT saved FROM versions WHERE rowid=?", (old[i][0],)).fetchone()[0] for i in (0, 1)], [1782900000, 1798700000]); db.close()
    a.write(C, {"main": b"tras actualizar"}); eq(a.sync(SIM_TIME=1790000001), OK, a.out); eq(b.sync(), OK, b.out)
    eq(b.read(C), {"main": b"tras actualizar"})
    db = sqlite3.connect(data / "savesync.db")
    eq(db.execute("SELECT COUNT(*) FROM versions").fetchone()[0] >= before[0], True)
    eq(abs(db.execute("SELECT saved FROM versions WHERE tid=? ORDER BY version DESC", (C,)).fetchone()[0] - 1790000001) < 5, True); db.close()
    return srv


def web(srv, y):
    def go(method, path, form=None, cookie="", port=None, **more):
        c = http.client.HTTPConnection("127.0.0.1", port or srv.port, timeout=10)
        h = {"Cookie": cookie} if cookie else {}
        h.update({k.replace("_", "-"): v for k, v in more.items()})
        c.request(method, path, urlencode(form) if form else None, h)
        r = c.getresponse()
        return r.status, r.read(), r.getheader("Set-Cookie") or ""
    eq(go("GET", "/salud")[:2], (200, b"ok\n"))
    eq(go("GET", f"/juego/{B}")[0], 303); eq(go("GET", f"/bajar/{B}/1")[0], 303)
    eq(go("POST", "/entrar", {"user": "ana", "pw": "mala"})[0], 403)
    st, _, ck = go("POST", "/entrar", {"user": "ana", "pw": "contrasena1"}); eq(st, 303)
    assert "HttpOnly" in ck and "SameSite=Strict" in ck
    ck = ck.split(";")[0]
    st, page, _ = go("GET", "/", cookie=ck); eq(st, 200)
    assert b"viaje" in page and "Juego ñ".encode() in page
    csrf = re.search(rb'name="csrf" value="([^"]+)"', page)[1].decode()
    eq(go("POST", "/codigo", {"csrf": "no"}, ck)[0], 403)
    eq(go("POST", "/codigo", {"csrf": csrf}, ck)[0], 303)
    page = go("GET", "/", cookie=ck, Host="saves.ejemplo.com")[1]
    code = re.search(rb'class="code">([^<]+)<', page)[1].decode()
    want = server.qr.svg(f"savesync:saves.ejemplo.com#{code.replace('-', '')}").encode()
    assert want in page and b"<strong>saves.ejemplo.com</strong>" in page
    # From the PC itself there is no telling which address works for the console, unless there is a tunnel or it is set.
    eq(server.public_address("localhost:8380"), ""); eq(server.public_address("192.168.1.5:8380"), "192.168.1.5")
    server._quick[:] = time.time(), "a-b.trycloudflare.com"
    eq(server.public_address("localhost:8380"), "a-b.trycloudflare.com"); eq(server.public_address("192.168.1.5:8380"), "a-b.trycloudflare.com")
    eq(server.public_address("saves.ejemplo.com"), "saves.ejemplo.com"); eq(server.public_address("<x>"), "a-b.trycloudflare.com")
    os.environ["SAVESYNC_URL"] = "https://mio.es/"; eq(server.public_address("localhost"), "mio.es"); del os.environ["SAVESYNC_URL"]
    server._quick[:] = 0, ""
    w = Console("web <b>x"); w.pair(srv.addr, code)
    page = go("GET", "/", cookie=ck)[1]
    assert b"web &lt;b&gt;x" in page and b"<b>x" not in page
    # Going back to an old version creates a new one, and the consoles receive it.
    old = y.read(A); y.select(A, B); y.write(A, {"main": b"mala"}); eq(y.sync(), OK)
    v = y.state(A)[1]
    eq(go("POST", "/volver", {"csrf": csrf, "tid": A, "v": v - 1}, ck)[0], 303)
    eq(y.sync(), OK); eq(y.read(A), old); eq(y.state(A), ("O", v + 1, v + 1))
    eq(go("GET", f"/juego/{A}", cookie=ck)[0], 200)
    st, blob, _ = go("GET", f"/bajar/{A}/1", cookie=ck); eq((st, blob[:4]), (200, b"SSPK"))
    eq(go("POST", "/fijar", {"csrf": csrf, "tid": A, "v": 1, "on": 1}, ck)[0], 303)
    eq(go("GET", f"/icono/{A}", cookie=ck)[0], 404); eq(go("GET", f"/icono/{A}")[0], 303)
    assert "Dejar de fijar".encode() in go("GET", f"/juego/{A}", cookie=ck)[1]
    # Revoke.
    dev = (y.sd / "server.txt").read_text().split()[4]
    eq(go("POST", "/revocar", {"csrf": csrf, "id": dev}, ck)[0], 303); eq(y.sync(SIM_TRACE=1) % 100, AUTH); eq(y.out.count("NEWS 2"), 1)
    eq(go("POST", "/salir", {"csrf": csrf}, ck)[0], 303); eq(go("GET", f"/juego/{A}", cookie=ck)[0], 303)
    # Through the tunnel each visitor's real IP address counts; on the normal port it can't be faked.
    def bad(n, port=None, **h):
        return 429 in [go("POST", "/entrar", {"user": "ana", "pw": "mala"}, port=port, **h)[0] for _ in range(n)]
    eq(bad(12, srv.tunnel, CF_Connecting_IP="203.0.113.5"), True)
    st, _, ck = go("POST", "/entrar", {"user": "ana", "pw": "contrasena1"}, port=srv.tunnel,
                   CF_Connecting_IP="203.0.113.6", X_Forwarded_Proto="https"); eq((st, "Secure" in ck), (303, True))
    assert bad(12, CF_Connecting_IP="203.0.113.7") and bad(1, CF_Connecting_IP="203.0.113.8")
    # An unread body can't be slipped in as another request on the same connection.
    with socket.create_connection(("127.0.0.1", srv.port)) as c:
        c.settimeout(5)
        c.sendall(b"GET / HTTP/1.1\r\nHost: x\r\nContent-Length: 40\r\n\r\nGET /salud HTTP/1.1\r\nHost: x\r\n\r\n       ")
        got = b""
        while d := c.recv(65536):
            got += d
        eq(got.count(b"HTTP/1.1 "), 1)


def together(srv, data):
    a, b = tunnel(srv, data)
    history(srv, data, a, b)
    account(srv, data, a, b)
    live(srv, data, a, b)
    return a, b


t0 = time.time()
data = TMP / "data"
srv = None
try:
    cli(data, "adduser", "ana", stdin="contrasena1\n")
    srv = Srv(data)
    srv, x, y, z = scenarios(srv, data)
    attacker(srv, y)
    # None of these four touches what the others use.
    with ThreadPoolExecutor(4) as pool:
        one = pool.submit(together, srv, data)
        rest = [pool.submit(f, srv, data) for f in (faults, folders, comeback)]
        a, b = one.result()
        n = sum(j.result() or 0 for j in rest)
    srv = upgrade(srv, data, a, b)
    web(srv, y)
    assert "ERROR" not in (TMP / "server.log").read_text(), (TMP / "server.log").read_text()[-3000:]
    print(f"sync: OK ({passed} checks, {n} simulated power cuts and failures, {time.time() - t0:.0f} s)")
finally:
    if srv:
        srv.stop()
shutil.rmtree(TMP)
