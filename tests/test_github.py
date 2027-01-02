"""Several simulated consoles syncing through a GitHub repository (a fake one, see
fake_github.py), without a server. Usage: test_github.py build/simcon_gh"""
import base64, hashlib, os, re, shutil, struct, subprocess, sys, tempfile, time, traceback
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from fake_github import GitHub, Repo

SIM = str(Path(sys.argv[1]).resolve())
A, B, C = "0004000000055D00", "000400000011C400", "00040000001B5000"
OK, NOT_PAIRED, OFFLINE, NET, AUTH, PROTO, IO, SRV, CANCEL, SAVE = range(10)
TMP = Path(tempfile.mkdtemp(prefix="savesync-gh-"))
REPO, OLD = "ana/resume-3ds-saves", "ana/partidas-3ds"
passed = 0
hx = lambda s: s.encode().hex()


def eq(got, want, what=""):
    global passed
    assert got == want, f"{what}: {got!r} != {want!r}"
    passed += 1


class Console:
    def __init__(self, gh, name):
        self.gh, self.name, self.root = gh, name, TMP / f"{gh.port}-{name}"
        self.sd = self.root / "3ds/SaveSync"
        for d in ("state", "req", "backups", "tmp"):
            (self.sd / d).mkdir(parents=True, exist_ok=True)
        for d in ("saves", "secure"):
            (self.root / d).mkdir(exist_ok=True)

    def raw(self, *args, **env):
        e = {"SIM_ROOT": str(self.root), "PATH": os.environ["PATH"], "SIM_GITHUB": str(self.gh.port), "SIM_TRACE": "1",
             **{k: str(v) for k, v in env.items()}}
        r = subprocess.run([SIM, *args], env=e, capture_output=True, timeout=60)
        self.out = (r.stdout + r.stderr).decode(errors="replace")
        assert "Sanitizer" not in self.out and "runtime error" not in self.out, self.out
        return r

    def run(self, *args, **env):
        return self.raw(*args, **env).returncode

    def join(self, *repo, want=OK, **env):
        eq(self.run("github", self.name, *repo, **env), want, self.out)

    def sync(self, **env):
        return self.run("sync", **env)

    def ok(self, **env):
        eq(self.sync(**env), OK, self.out)

    def api(self, method, path, body=None, want=200, **env):
        f = self.root / "body"
        if body is not None:
            f.write_bytes(body if isinstance(body, bytes) else body.encode())
        r = self.raw("api", method, path, *([str(f)] if body is not None else []), **env)
        eq(r.returncode, OK, self.out)
        status, _, data = r.stdout.partition(b"\n")
        eq(int(status), want, (path, data[:200]))
        return data

    def select(self, *tids):
        (self.sd / "games.txt").write_text("".join(t + "\n" for t in tids))

    def selected(self):
        return sorted((self.sd / "games.txt").read_text().split())

    def write(self, tid, data):
        shutil.rmtree(self.root / "saves" / tid, ignore_errors=True)
        (self.root / "saves" / tid / "sub").mkdir(parents=True)
        (self.root / "saves" / tid / "main").write_bytes(data)
        (self.root / "saves" / tid / "sub/b").write_bytes(data[::-1])

    def read(self, tid):
        p = self.root / "saves" / tid / "main"
        return p.read_bytes() if p.exists() else None

    def state(self, tid):
        p = self.sd / "state" / (tid + ".txt")
        f = p.read_text().split() if p.exists() else None
        return (f[4], int(f[2]), int(f[5])) if f else None

    def ask(self, tid, what):
        (self.sd / "req" / (tid + ".txt")).write_text(what)

    def tokens(self):
        return (self.sd / "github.txt").read_text().split()


def world(*repos):
    gh = GitHub(*(repos or [Repo(REPO)]))
    return gh, gh.repos[repos[0].name if repos else REPO], Console(gh, "Salón"), Console(gh, "Viaje")


def basics():
    gh, repo, x, y = world()
    eq(x.sync(), NOT_PAIRED)
    x.join(); y.join()
    assert f"REPO {REPO} main 1" in x.out, x.out
    eq(sorted(repo.files), ["README.md", "index.txt"]); assert "private" in repo.files["README.md"].decode()
    index = repo.files["index.txt"].decode().split("\n")
    eq([l.split()[3] for l in index if l.startswith("d ")], ["Salón", "Viaje"])
    cfg = (x.sd / "server.txt").read_text().split()
    eq((cfg[0], cfg[1], cfg[2], cfg[4]), ("GH1", REPO, "main", index[0].split()[2]))
    # Signing in to the same place again doesn't create another console.
    x.join(); eq((x.sd / "server.txt").read_text().split(), cfg); eq(repo.files["index.txt"].decode().count("\nd "), 2)

    # Upload, download, conflict: the same as against the server.
    x.select(A); x.write(A, b"uno" * 30000); x.ok(); eq(x.state(A), ("O", 1, 1)); assert "LIGHT" in x.out
    eq(sorted(repo.files), ["README.md", f"history/{A}.txt", "index.txt", f"saves/{A}/00001.sspk"])
    y.ok(); eq((y.read(A), y.state(A), y.selected()), (b"uno" * 30000, ("O", 1, 1), [A]))
    n = len(gh.requests); y.ok(); eq(len(gh.requests) - n, 2, "with no changes two requests are enough")
    commits = len(repo.log)
    y.write(A, b"dos"); y.ok(); eq(y.state(A), ("O", 2, 2)); eq(len(repo.log), commits + 1, "one save, one commit")
    x.ok(); eq(x.read(A), b"dos")
    x.write(A, b"de x"); y.write(A, b"de y"); x.ok(); y.ok(); eq(y.state(A)[0], "C"); assert "NEWS 0" in y.out
    y.ask(A, "local 3"); y.ok(); eq(y.state(A), ("O", 4, 4)); x.ok(); eq(x.read(A), b"de y")
    y.write(A, b"otra"); y.ok(); x.write(A, b"mia"); x.ok(); x.ask(A, "cloud 5"); x.ok(); eq((x.read(A), x.state(A)), (b"otra", ("O", 5, 5)))
    # Sizes that leave the base64 with and without padding, and a large one.
    for i in (1, 2, 3, 1535, 1536, 1537, 700_001):
        d = os.urandom(i); x.write(A, d); x.ok(); y.ok(); eq(y.read(A), d, i)
    # Removing a game on one removes it on all of them.
    x.select(); x.ok(); y.ok(); eq(y.selected(), [])
    gh.shutdown()


def tokens():
    gh, repo, x, y = world()
    x.join(); y.join(); x.select(A); x.write(A, b"uno"); x.ok()
    first = x.tokens(); eq(first[0], "Iv23prueba")
    # Expires after 8 hours: it renews on its own, even in the middle of a pass, and is stored.
    gh.access.clear(); x.ok(); second = x.tokens(); assert second[1:] != first[1:]; assert second[1] in gh.access
    y.ok(); eq(y.read(A), b"uno")
    x.write(A, b"dos"); n = [0]
    def expire(path):
        n[0] += path.startswith("POST /graphql")
        if n[0] == 1: gh.access.clear(); n[0] = 2
    gh.before = expire; x.ok(); gh.before = None; eq(x.state(A), ("O", 2, 2)); eq(repo.log[-1].endswith("from Salón"), True)
    # The module and the app at once: the renewal only works for one, and neither is locked out.
    for gap in ("0", "0", "300", "300"):
        gh.access.clear()
        with ThreadPoolExecutor(3) as ex:
            eq(list(ex.map(lambda i: subprocess.run([SIM, "api", "GET", "/v1/whoami"], capture_output=True,
               env={"SIM_ROOT": str(x.root), "SIM_GITHUB": str(gh.port), "SIM_GAP": gap}).returncode if not time.sleep(i * 0.15) else 0, range(6))), [OK] * 6)
    # A game is opened at any point of the renewal: the token, which is only given once, isn't lost.
    cut = 0
    for i in range(1, 40):
        gh.access.clear(); cut += x.sync(SIM_CANCEL=i) != OK; gh.access.clear(); x.ok()
    assert cut > 5, cut
    # Another one is replacing it, or the console was turned off right then: between deleting and renaming.
    f = x.sd / "github.txt"; f.rename(x.sd / "github.txt.new"); x.ok(); gh.access.clear(); x.ok(); assert f.exists()
    (x.sd / "github.txt.new").write_text("Iv23prueba ghu_a gh"); f.rename(x.sd / "a"); eq(x.sync() % 100, AUTH); (x.sd / "a").rename(f); x.ok()
    # No renewal possible: the user is told, and after signing in again it is still the same console.
    gh.access.clear(); gh.refresh.clear(); eq(x.sync() % 100, AUTH); assert "NEWS 2" in x.out
    cfg = (x.sd / "server.txt").read_text(); x.join(); eq((x.sd / "server.txt").read_text(), cfg); x.ok(); eq(x.state(A), ("O", 2, 2))
    # An app with tokens that don't expire.
    gh.expiring = False; x.join(); eq(x.tokens()[2], "-"); x.ok(); gh.access.clear(); eq(x.sync() % 100, AUTH)
    # The SD card won't store the new token: this pass still ends well.
    gh.expiring = True; y.join(); gh.access.clear(); y.write(A, b"tres"); y.ask(A, "local 2"); eq(y.sync(SIM_FAIL=1) % 100 in (OK, IO), True)
    # Nobody answers, or the user says no.
    gh.deny = "access_denied"; x.join(want=43); gh.deny = "expired_token"; x.join(want=42); gh.deny = None
    # The token never shows up in the logs or in any other file.
    for f in x.sd.rglob("*"):
        if f.is_file() and f.name != "github.txt": assert b"ghu_" not in f.read_bytes() and b"ghr_" not in f.read_bytes(), f
    gh.shutdown()


def races():
    gh, repo, x, y = world()
    x.join(); y.join(); x.select(A); x.write(A, b"base"); x.ok(); y.ok()
    # Another console saves something else between the read and the commit: redone, nothing lost.
    y.write(B, b"de y"); y.select(A, B); state = {"hecho": False}
    def meddle(path):
        if path.startswith("POST /graphql") and not state["hecho"]:
            state["hecho"] = True; gh.before = None
            y.ok()
    x.write(A, b"nueva"); gh.lock = __import__("contextlib").nullcontext()
    gh.before = meddle; x.ok(); eq(state["hecho"], True); eq(x.state(A), ("O", 2, 2)); y.ok(); eq(y.read(A), b"nueva")
    x.ok(); eq((x.read(B), x.selected()), (b"de y", [A, B]))
    # Both upload the SAME game at once: one wins and the other asks.
    state["hecho"] = False; x.write(A, b"x gana?"); y.write(A, b"y gana")
    gh.before = meddle; x.ok(); eq((x.state(A)[0], y.state(A)[0]), ("C", "O")); eq(repo.files[f"history/{A}.txt"].decode().count("v "), 3)
    x.ok(); x.ask(A, f"cloud {x.state(A)[2]}"); x.ok(); eq(x.read(A), b"y gana")
    # Cut off before or after being saved. It never shows up twice or as a conflict.
    for how in ("cut", "swallow"):
        left = [1]
        def once(path):
            if path.startswith("POST /graphql") and left[0]: left[0] -= 1; return how
        v = x.state(A)[1]; n = len(repo.log); x.write(A, how.encode()); gh.before = once; x.ok(); gh.before = None
        eq((x.state(A), len(repo.log)), (("O", v + 1, v + 1), n + 1), how); y.ok(); eq(y.read(A), how.encode())
    # GitHub answers with the previous state right after saving: it doesn't count as a change.
    x.write(A, b"fin"); x.ok(SIM_AGAIN=1); eq(x.out.count("LIGHT"), 1)
    # Down, overloaded or without access.
    def always(code): return lambda path: code
    for code, want in ((502, NET), (503, NET), (403, SRV), (429, SRV), (404, AUTH)):
        gh.before = always(code); eq(x.sync() % 100, want, code)
    # It doesn't accept a save: the log keeps what it answered, how big it was and how long it took.
    v = x.state(A)[1]; x.write(A, bytes(300000)); gh.before = lambda what: 408 if "POST" in what else None; eq(x.sync() % 100, SRV)
    assert re.search(r'GitHub no lo ha guardado: POST blobs: 408, 78\d KB en \d+ s: \{"message": "no"\}\n', x.out), x.out
    gh.before = None; x.ok(); eq(x.state(A), ("O", v + 1, v + 1)); assert re.search(r"subida la version \d+ \(58\d KB en \d+ s\)", x.out), x.out; x.write(A, b"fin"); x.ok()
    gh.before = None; repo.granted = False; eq(x.sync() % 100, AUTH); assert "NEWS 2" in x.out; repo.granted = True; x.ok()
    # Power cuts halfway through the download, one per write to the SD card.
    y.ok(); y.write(A, b"larga" * 9000); y.ok(); eq(y.state(A)[0], "O"); count = x.root / "count"; keep = x.root.with_suffix(".bak"); shutil.copytree(x.root, keep)
    x.ok(SIM_COUNT=count); total = int(count.read_text()); asked = 0
    for i in range(1, total + 1):
        shutil.rmtree(x.root); shutil.copytree(keep, x.root)
        eq(x.sync(SIM_CRASH=i), 77, i); x.sync(); x.ok()
        if x.state(A)[0] == "C":  # the state was lost: it asks, but doesn't choose on its own or touch the save
            asked += 1; eq(x.read(A), b"fin", i); x.ask(A, f"cloud {x.state(A)[2]}"); x.ok()
        eq((x.read(A) == b"larga" * 9000, x.state(A)[0]), (True, "O"), (i, x.out))
    assert asked < 4, asked
    # The repository is deleted and created again: its numbers are not the old ones.
    gh.repos[REPO] = Repo(REPO); eq(x.sync() % 100, AUTH); old = (x.sd / "server.txt").read_text()
    x.join(); assert (x.sd / "server.txt").read_text() != old; x.ok(); eq(x.state(A), ("O", 1, 1))
    gh.shutdown(); return total


# 48x48, red grows to the right and green downwards; and another one that isn't 48x48.
JPG = base64.b64decode(
    "/9j/4AAQSkZJRgABAQAAAQABAAD/2wBDAAMCAgMCAgMDAwMEAwMEBQgFBQQEBQoHBwYIDAoMDAsKCwsNDhIQDQ4RDgsLEBYQERMUFRUVDA8XGBYUGBIUFRT/2wBDAQMEBA"
    "UEBQkFBQkUDQsNFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBT/wAARCAAwADADASIAAhEBAxEB/8QAHwAAAQUBAQEBAQEAAAAA"
    "AAAAAAECAwQFBgcICQoL/8QAtRAAAgEDAwIEAwUFBAQAAAF9AQIDAAQRBRIhMUEGE1FhByJxFDKBkaEII0KxwRVS0fAkM2JyggkKFhcYGRolJicoKSo0NTY3ODk6Q0RFRk"
    "dISUpTVFVWV1hZWmNkZWZnaGlqc3R1dnd4eXqDhIWGh4iJipKTlJWWl5iZmqKjpKWmp6ipqrKztLW2t7i5usLDxMXGx8jJytLT1NXW19jZ2uHi4+Tl5ufo6erx8vP09fb3"
    "+Pn6/8QAHwEAAwEBAQEBAQEBAQAAAAAAAAECAwQFBgcICQoL/8QAtREAAgECBAQDBAcFBAQAAQJ3AAECAxEEBSExBhJBUQdhcRMiMoEIFEKRobHBCSMzUvAVYnLRChYkNO"
    "El8RcYGRomJygpKjU2Nzg5OkNERUZHSElKU1RVVldYWVpjZGVmZ2hpanN0dXZ3eHl6goOEhYaHiImKkpOUlZaXmJmaoqOkpaanqKmqsrO0tba3uLm6wsPExcbHyMnK0tPU"
    "1dbX2Nna4uPk5ebn6Onq8vP09fb3+Pn6/9oADAMBAAIRAxEAPwD8+rHROny10FjonT5a37LROny1v2WidPlr95xGP8zy8ozPbUwbHROny10FjonT5a3rHROny10FjonT5a"
    "+bxGP8z9ryjM9tTAsdE6fLXQWOidPlrfstE6fLXQWOidPlr5vEY/zP2vKMz21PHrHROny10FjonT5a37LROny10FjonT5aeIx/mf5oZRme2pgWOidPlroLHROny1vWOidP"
    "lroLLROny183iMf5n7XlGZ7amDY6J0+WugsdE6fLW9Y6J0+WugsdE6fLXzeIx/mfteUZntqePWOidPlroLHROny1v2OidPlroLHROny08Rj/ADP80MozPbUwLHROny10Fj"
    "onT5a37LROny10FjonT5a+bxGP8z9qyjM9tTAsdE6fLXQWOidPlrfsdE6fLXQWOidPlr5vEY/zP2vKMz21P//Z")
NARROW = base64.b64decode(
    "/9j/4AAQSkZJRgABAQAAAQABAAD/2wBDABsSFBcUERsXFhceHBsgKEIrKCUlKFE6PTBCYFVlZF9VXVtqeJmBanGQc1tdhbWGkJ6jq62rZ4C8ybqmx5moq6T/2wBDARweHi"
    "gjKE4rK06kbl1upKSkpKSkpKSkpKSkpKSkpKSkpKSkpKSkpKSkpKSkpKSkpKSkpKSkpKSkpKSkpKSkpKT/wAARCAAwACgDASIAAhEBAxEB/8QAHwAAAQUBAQEBAQEAAAAA"
    "AAAAAAECAwQFBgcICQoL/8QAtRAAAgEDAwIEAwUFBAQAAAF9AQIDAAQRBRIhMUEGE1FhByJxFDKBkaEII0KxwRVS0fAkM2JyggkKFhcYGRolJicoKSo0NTY3ODk6Q0RFRk"
    "dISUpTVFVWV1hZWmNkZWZnaGlqc3R1dnd4eXqDhIWGh4iJipKTlJWWl5iZmqKjpKWmp6ipqrKztLW2t7i5usLDxMXGx8jJytLT1NXW19jZ2uHi4+Tl5ufo6erx8vP09fb3"
    "+Pn6/8QAHwEAAwEBAQEBAQEBAQAAAAAAAAECAwQFBgcICQoL/8QAtREAAgECBAQDBAcFBAQAAQJ3AAECAxEEBSExBhJBUQdhcRMiMoEIFEKRobHBCSMzUvAVYnLRChYkNO"
    "El8RcYGRomJygpKjU2Nzg5OkNERUZHSElKU1RVVldYWVpjZGVmZ2hpanN0dXZ3eHl6goOEhYaHiImKkpOUlZaXmJmaoqOkpaanqKmqsrO0tba3uLm6wsPExcbHyMnK0tPU"
    "1dbX2Nna4uPk5ebn6Onq8vP09fb3+Pn6/9oADAMBAAIRAxEAPwDCVKlVKcqVKqV2uQqcxipUipT1SpFSsnI7qcxipRU6pRWbkdcZ6FVUqVUpypUipTcj5ynMaqVIqU9UqR"
    "UrJyO6nMYqUVOqUVm5HZGehVVKkVKeqVIqU3I+cpzGqlSKlPVKkVKzcjupzGKlFTqlFZuR1xnof//Z")


def pieces():
    """What doesn't arrive at /graphql within its 5 s goes through the Git routes: with no gaps, and with the same guarantees."""
    gh, repo, x, y = world()
    big = lambda c, n=300000: bytes([c]) + os.urandom(n)
    asked = lambda: [r.split("/repos/ana/")[-1].split("/", 1)[-1] if "/repos/" in r else r for r in gh.requests if not r.startswith("GET")]
    x.join(); y.join(); x.select(A, B); y.ok()
    # A big one goes in pieces straight away; a small one, in a single request.
    a = big(1); x.write(A, a); x.write(B, b"chica"); gh.requests.clear(); x.ok()
    eq((x.state(A), x.state(B)), (("O", 1, 1), ("O", 1, 1))); eq(asked()[1:], ["git/blobs", "git/trees", "git/commits", "git/refs/heads/main", "POST /graphql"])  # the first one, the list of games
    eq(len(repo.log), len(set(repo.commits))); y.ok(); eq((y.read(A), y.read(B)), (a, b"chica"))
    # The Wi-Fi is so slow that not even a small one makes it: it goes in pieces, in that same pass.
    gh.patience = 500; x.write(B, b"lenta"); x.ok(); eq(x.state(B), ("O", 2, 2)); assert "GitHub no lo ha guardado: 499" in x.out, x.out
    y.ok(); eq(y.read(B), b"lenta"); gh.patience = 1 << 30; eq(gh.lost, 0)
    # Another console saves something else just before the last step: redone, without sending the save again.
    gh.lock = __import__("contextlib").nullcontext(); done = []
    def meddle(path):
        if path.startswith("PATCH") and not done: done.append(1); gh.before = None; y.ok()
    y.write(B, b"de y"); a = big(2); x.write(A, a); gh.requests.clear(); gh.before = meddle; x.ok(); eq((done, x.state(A)), ([1], ("O", 2, 2)))
    eq((asked().count("git/blobs"), asked().count("git/refs/heads/main")), (1, 2)); x.ok(); y.ok(); eq((x.read(B), y.read(A)), (b"de y", a))
    # Both upload the SAME big one: one wins and the other asks.
    done.clear(); x.write(A, big(3)); a = big(4); y.write(A, a); gh.before = meddle; x.ok(); eq((x.state(A)[0], y.state(A)[0]), ("C", "O"))
    x.ok(); x.ask(A, f"cloud {x.state(A)[2]}"); x.ok(); eq(x.read(A), a)
    # Each request is cut off, before or after being done: it never shows up twice, halfway or as a conflict.
    for step in ("blobs", "trees", "commits", "refs"):
        for how in ("cut", "swallow"):
            left = [1]
            def once(path):
                if not path.startswith("GET") and "/git/" + step in path and left[0]: left[0] -= 1; return how
            v, n, a = x.state(A)[1], len(repo.log), big(5); x.write(A, a); gh.before = once; x.ok(); gh.before = None
            eq((x.state(A), len(repo.log), left), (("O", v + 1, v + 1), n + 1, [0]), (step, how)); y.ok(); eq(y.read(A), a)
    # Each one is refused, and nothing changes in the repository; afterwards it goes up.
    for step in ("blobs", "trees", "commits", "refs"):
        for code, want in ((403, SRV), (502, NET), (422, AUTH)):
            v, head, a = x.state(A)[1], repo.head, big(6); x.write(A, a); gh.before = lambda p: code if not p.startswith("GET") and "/git/" + step in p else None
            eq((x.sync() % 100, repo.head), (want, head), (step, code)); gh.before = None; x.ok(); eq(x.state(A), ("O", v + 1, v + 1)); y.ok(); eq(y.read(A), a)
    # The permission expires between two pieces.
    for step in ("trees", "refs"):
        left = [1]
        def expire(path):
            if not path.startswith("GET") and "/git/" + step in path and left[0]: left[0] = 0; gh.access.clear()
        v = x.state(A)[1]; x.write(A, big(7)); gh.before = expire; x.ok(); gh.before = None; eq(x.state(A), ("O", v + 1, v + 1), step)
    # The oldest ones are dropped the same way.
    gh.patience = 500
    for i in range(20): x.write(A, big(8, 50)); x.ok()
    gh.patience = 1 << 30
    eq(len([f for f in repo.files if f.startswith(f"saves/{A}/")]), 30)
    y.ok(); eq(y.read(A), x.read(A)); gh.shutdown()


def slow():
    """The real 5 s, by the clock, over the slowest Wi-Fi anybody has reported."""
    gh, repo, x, y = world()
    x.join(); y.join(); x.select(A); x.ok(); y.ok(); a = os.urandom(36000); x.write(A, a); gh.speed = 12; x.ok()
    assert re.search(r"GitHub no lo ha guardado: 499, 9\d KB en [78] s", x.out), x.out
    eq(x.state(A), ("O", 1, 1)); gh.speed = None; y.ok(); eq(y.read(A), a); gh.shutdown()


def moments():
    """There are bad moments for an upload: it is left for later, and everything else goes on."""
    gh, repo, x, y = world()
    x.join(); y.join(); x.select(A, B); x.write(A, b"a1"); x.write(B, b"b1"); x.ok(); y.ok()
    # Before opening a game: what is new comes down, and what was pending doesn't go up, or get lost.
    y.write(B, b"b2"); y.ok(); x.write(A, b"a2"); n = len(repo.log); eq(x.sync(SIM_ROOM=0), 100)
    eq((x.read(B), x.state(A)[0], len(repo.log)), (b"b2", "U", n)); assert "00055D00: se subirá más tarde" in x.out, x.out
    x.ok(); eq(x.state(A), ("O", 2, 2)); y.ok(); eq(y.read(A), b"a2")
    # Nor does the user's answer.
    x.write(A, b"a3"); y.write(A, b"otra"); y.ok(); x.ok(); eq(x.state(A)[0], "C"); x.ask(A, "local 3"); eq(x.sync(SIM_ROOM=0), 100)
    x.ok(); eq(x.state(A), ("O", 4, 4)); y.ok(); eq(y.read(A), b"a3")
    # The first one, which the cloud doesn't have yet.
    x.select(A, B, C); x.write(C, b"c1"); eq(x.sync(SIM_ROOM=0), 100); eq(x.state(C)[0], "U"); x.ok(); eq(x.state(C), ("O", 1, 1))
    # Closing the lid while playing.
    x.write(A, b"a4"); eq(x.run("live", A, "paused", SIM_ROOM=0), OK); assert "LIVE 5" in x.out, x.out
    eq(x.run("live", A, "paused"), OK); assert "LIVE 1" in x.out, x.out; eq(x.state(A), ("O", 5, 5))
    # The speed comes from the previous one: with 10 s left, the first fits and the one behind it doesn't.
    x.write(A, os.urandom(33000)); x.write(B, os.urandom(300000)); gh.speed = 20; eq(x.sync(SIM_ROOM=10), 100); gh.speed = None
    eq((x.state(A)[0], x.state(B)[0]), ("O", "U")); assert re.search(r"0011C400: se subirá más tarde \(58\d KB, unos \d\d s\)", x.out), x.out
    x.ok(); eq(x.state(B)[0], "O")
    # Opening a game with a newer save that wouldn't arrive in time: it isn't waited for, and it comes down later.
    y.ok(); y.write(B, os.urandom(300000)); y.ok(); x.ok(); y.write(B, os.urandom(300001)); y.ok(); n = x.read(B)
    eq(x.sync(SIM_ROOM_DOWN=0), 108); eq((x.read(B), x.state(B)[0]), (n, "D")); x.ok(); eq(x.read(B), y.read(B)); eq(x.state(B)[0], "O")
    # A game has been opened: the rest is for later.
    x.write(A, b"a8"); n = len(repo.log); eq(x.sync(SIM_ROOM=0, SIM_ROOM_DOWN=0), 108); eq(len(repo.log), n); x.ok(); y.ok(); eq(y.read(A), b"a8")
    # What is told to whoever is watching: how each game ended, in order.
    did = lambda c: dict(re.findall(r"DID (\w+) (\S)", c.out)); a, b, c = (t[8:] for t in (A, B, C))
    x.ok(); eq(did(x), {a: "O", b: "O", c: "O"}); x.write(A, b"a9"); eq(x.sync(SIM_ROOM=0), 100); eq(did(x), {a: "U", b: "O", c: "O"})
    x.ok(); y.write(A, b"y9"); y.ok(); eq(did(y)[a], "C"); gh.shutdown()


def public():
    """The icons of the public database (app/source/icondb.c)."""
    gh, repo, x, y = world()
    out, base = x.root / "icons", lambda t: ("base", t)
    zelda, mario, luigi, bank = "0004000000033600", "0004000000030700", "0004000000076500", "00040000000C9B00"
    gh.icons = {base(zelda): JPG, base(luigi): NARROW, ("region-free", bank): JPG}

    def get(*t):
        r = x.raw("dbicon", str(Path("build/romfs/icondb.bin").resolve()), str(out), *t)
        return [r.returncode] + [int(s) for s in r.stdout.split()]
    n = len(gh.requests); eq(get(zelda, mario, bank, luigi, "000400000F800100"), [OK, 200, 404, 200, 415, 404])
    eq(len(gh.requests) - n, 4, "not in the list: nobody is asked")
    data = out.read_bytes(); eq(len(data), 2 * 4608); eq(data[:4608], data[4608:])
    for i, v in enumerate(struct.unpack("<2304H", data[:4608])):
        b = i // 64; px = b % 6 * 8 + (i & 1 | i >> 1 & 2 | i >> 2 & 4); py = b // 6 * 8 + (i >> 1 & 1 | i >> 2 & 2 | i >> 3 & 4)
        got, want = (v >> 11 << 3, (v >> 5 & 63) << 2, (v & 31) << 3), (px * 5, py * 5, 128)
        assert max(abs(g - w) for g, w in zip(got, want)) < 24, (px, py, got, want)
    gh.before = lambda what: "cut" if "3dsdb" in what else None
    eq(get(zelda), [NET]); gh.before = lambda what: 503 if "3dsdb" in what else None
    eq(get(zelda), [OK, 503]); gh.before = None
    gh.shutdown()


def account():
    gh, repo, x, y = world()
    for c, d in ((x, "new3dsxl-majora"), (y, "new2dsxl-black")):
        c.join(); eq(c.api("POST", "/v1/me", f"{hx('La ' + c.name)} {d}"), b"")
    n = len(repo.log); x.api("POST", "/v1/me", f"{hx('La Salón')} new3dsxl-majora"); eq(len(repo.log), n, "no changes, no commit")
    lib = f"{A} 1 {hx('Zelda')}\n{B} 0 {hx('Mario')}\n"
    x.api("POST", "/v1/library", lib); n = len(repo.log); x.api("POST", "/v1/library", lib); eq(len(repo.log), n)
    y.api("POST", "/v1/library", f"{B} 1 {hx('Mario')}\n{C} 0 {hx('Kirby + 100% ñ-Ñ')}\n")
    # A: with no zeros, which GitHub takes for text and spoils unless it is asked for as a blob.
    icon = {A: bytes(1 + b % 255 for b in os.urandom(4608)), B: b"\0" + os.urandom(4607)}
    pack = lambda *t: b"".join(int(i, 16).to_bytes(8, "little") + icon[i] for i in t)
    x.api("POST", "/v1/icons", pack(A, B)); eq(repo.files[f"icons/{A}.bin"], icon[A])
    eq(y.api("POST", "/v1/icons/get", f"{A} {C} {B} "), pack(A, B)); y.api("POST", "/v1/icons", b"corto", want=400)
    x.select(A); x.write(A, b"uno"); x.ok(SIM_TIME=1790000000)

    def view(c, **env):
        out = c.api("GET", "/v1/overview", **env).decode().split("\n"); eq(out[-2:], ["end", ""])
        return [l.split() for l in out if l.startswith("d ")], {l.split()[1]: l.split()[2:] for l in out if l.startswith("g ")}
    d, g = view(y)
    eq([(bytes.fromhex(i[2]).decode(), i[3]) for i in d], [("La Salón", "new3dsxl-majora"), ("La Viaje", "new2dsxl-black")])
    eq((g[A][:3], abs(int(g[A][4]) - 1790000000) < 5, g[A][6], g[A][8], g[A][9], g[A][10]), (["1", "1", "1"], True, d[0][1], "new3dsxl-majora", "0", hx("Juego ñ 351488")))
    eq(bytes.fromhex(g[C][10]).decode(), "Kirby + 100% ñ-Ñ"); assert "Kirby+%2B+100%25+ñ-Ñ" in repo.files["library.txt"].decode()
    eq((bytes.fromhex(g[A][7]).decode(), g[B][0], g[B][2], g[B][9], g[C][1], g[C][9]), ("La Salón", "0", "0", "0,1", "0", "1"))
    # Dates come out in each console's time.
    for off in (0, 3600, -5 * 3600, 20700, 12345, -25 * 365 * 86400):
        t = int(view(y, SIM_CLOCK=off)[1][A][3]); assert abs(t - time.time() - off) < 30, (off, t)
    eq(bytes.fromhex(x.api("GET", "/v1/whoami").split()[0].decode()), b"ana")
    # Uninstalled on one: it no longer has it.
    y.api("POST", "/v1/library", f"{C} 0 {hx('Kirby + 100% ñ-Ñ')}\n"); eq(view(y)[1][B][9], "0")

    # History: pin, go back and prune.
    for i in range(2, 5):
        x.write(A, b"v%d" % i); x.ok()
    x.api("POST", f"/v1/pin/{A}/1?on=1", ""); x.api("POST", f"/v1/pin/{A}/9?on=1", "", want=404)
    x.api("POST", f"/v1/restore/{A}/2?parent=3", "", want=409); x.api("POST", f"/v1/restore/{A}/4?parent=4", "", want=400)
    eq(y.api("POST", f"/v1/restore/{A}/2?parent=4", ""), b"5\n"); assert f"saves/{A}/00005.sspk" not in repo.files
    x.ok(); eq(x.read(A), b"v2")
    h = lambda c: [l.split() for l in c.api("GET", f"/v1/history/{A}").decode().split("\n")[:-2]]
    eq([(i[0], i[3], bytes.fromhex(i[4]).decode(), i[5]) for i in h(x)][:2] + [h(x)[-1][3]],
       [("5", "0", "La Viaje (v2)", "new2dsxl-black"), ("4", "0", "La Salón", "new3dsxl-majora"), "1"])
    for i in range(6, 39):
        x.write(A, b"v%d" % i); x.ok()
    v = [int(i[0]) for i in h(x)]; eq(v, [*range(38, 8, -1), 1], "30 ultimas y la fijada")
    eq(sorted(int(f[-10:-5]) for f in repo.files if f.startswith("saves/")), sorted(v)); eq(len(repo.files[f"history/{A}.txt"].decode().split("\n")), 32)
    # A restored one shares its package with another: it isn't deleted while something uses it.
    y.ok(); x.api("POST", f"/v1/restore/{A}/9?parent=38", "")
    for i in range(40, 60):
        x.ok(); x.write(A, b"v%d" % i); x.ok()
    assert f"saves/{A}/00009.sspk" in repo.files; eq(9 in [int(i[0]) for i in h(x)], False)
    x.api("POST", f"/v1/restore/{A}/39?parent={h(x)[0][0]}", ""); x.ok(); eq(x.read(A), b"v9")
    # Each console on whatever date it likes: what is stored is when it really happened.
    for off, ago in ((3 * 365 * 86400 + 777, 5000), (-20 * 365 * 86400, 90000), (3600, 0)):
        x.write(A, b"uno, a %d" % off); x.ok(SIM_CLOCK=off, SIM_AGO=ago)
        real = int([l for l in repo.files["index.txt"].decode().split("\n") if l.startswith("g " + A)][0].split()[8]); assert abs(time.time() - ago - real) < 30, (off, real)
        t = int(view(y, SIM_CLOCK=-86400 * 1000)[1][A][4]); assert abs(t - (time.time() - 86400 * 1000 - ago)) < 30, (off, t)
    x.write(A, b"sin fecha"); x.ok(SIM_CLOCK=99999); eq(view(y)[1][A][4], "0", "unknown stays unknown")
    gh.shutdown()


def big():
    """Large account: 250 games with a save and 900 installed."""
    gh, repo, x, y = world(Repo("ana/otro", private=False), Repo(REPO, branch="mi-rama/2"))
    x.join(REPO); assert "REPO ana/otro main 0" in x.out; eq((x.sd / "server.txt").read_text().split()[1:3], [REPO, "mi-rama/2"]); repo = gh.repos[REPO]
    tids = ["%016X" % (0x0004000000100000 + i * 0x100) for i in range(900)]
    x.api("POST", "/v1/library", "".join(f"{t} 1 {hx('Un juego de nombre largo, el ' + t)}\n" for t in tids))
    head, *rest = repo.files["index.txt"].decode().split("\n", 1)
    dev = rest[0].split()[2]
    line = lambda t: f"g {t} 1 0 0 {'0' * 64} 0 0 0 - - - {'Un+juego+de+nombre+largo,+el+' + t}\n"
    x.select(*tids[:250]); x.ok(); eq(repo.files["index.txt"].decode().count("\ng "), 250)
    assert len(repo.files["index.txt"]) < 96 * 1024
    x.write(tids[3], b"si"); x.ok(); y.join(REPO); y.ok(); eq((y.read(tids[3]), len(y.selected())), (b"si", 250))
    x.select(*tids[:257]); eq(x.sync() % 100 in (SRV, OK), True)
    # An index that can't be understood is left alone.
    bad = dict(repo.files); bad["index.txt"] = b"<html>"; repo.add(bad, "roto"); n = repo.head
    eq(x.sync() % 100, PROTO); eq(repo.head, n)
    gh.shutdown()


def moving():
    """Two consoles with their own server move to GitHub, and one goes back."""
    root = Path(__file__).resolve().parents[1]
    srv = [sys.executable, "-B", str(root / "server/savesync_server.py"), "--data", str(TMP / "srv")]
    subprocess.run([*srv, "adduser", "ana"], input="contrasena1\n", text=True, check=True, capture_output=True)
    p = subprocess.Popen([*srv, "serve", "--host", "127.0.0.1", "--port", "0"], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
    try:
        port = int(p.stdout.readline().strip().rsplit(":", 1)[1])
        code = lambda: subprocess.run([*srv, "code", "ana"], text=True, capture_output=True, check=True).stdout.strip()
        gh, repo, x, y = world()
        for c in (x, y): eq(c.run("pair", f"127.0.0.1:{port}", code(), c.name), OK, c.out)
        x.select(A)
        for i in range(4): x.write(A, b"v%d" % i); x.ok()
        y.ok(); eq((y.read(A), y.state(A)), (b"v3", ("O", 4, 4))); y.write(A, b"mas nueva"); y.ok()
        x.join(); x.ok(); eq(x.state(A), ("O", 1, 1), "x sube la suya: v3")
        # and has a different one: nothing is overwritten, it asks.
        y.join(); y.ok(); eq((y.state(A)[0], y.read(A)), ("C", b"mas nueva")); y.ask(A, "local 1"); y.ok(); x.ok(); eq(x.read(A), b"mas nueva")
        # With the same save on both there is nothing to ask.
        y.select(A, B); y.write(B, b"igual"); x.write(B, b"igual"); y.ok(); x.ok(); eq((x.state(B), y.state(B)), (("O", 1, 1), ("O", 1, 1)))
        eq(x.run("pair", f"127.0.0.1:{port}", code(), x.name), OK); x.ok(); eq(x.state(A)[0], "O"); eq(x.read(A), b"mas nueva")
        gh.shutdown()
    finally:
        p.terminate(); p.wait()


def automatic():
    """Access to the whole account: the app creates the repository."""
    gh = GitHub(Repo("ana/trabajo", granted=False)); x, y, z = (Console(gh, n) for n in ("Salón", "Viaje", "Limitada"))
    with ThreadPoolExecutor(2) as ex:  # both at once, and neither finds it ready
        eq(list(ex.map(lambda c: c.run("github-todo", c.name), (x, y))), [OK, OK], x.out + y.out)
    repo = gh.repos[REPO]; eq((sorted(gh.repos), repo.private, gh.repos["ana/trabajo"].log), ([REPO, "ana/trabajo"], True, []))
    eq((x.sd / "server.txt").read_text().split()[1], REPO); eq(x.tokens()[0], "Ov23prueba")
    x.select(A); x.write(A, b"uno"); x.ok(); y.ok(); eq(y.read(A), b"uno")
    gh.access.clear(); y.write(A, b"dos"); y.ok(); x.ok(); eq(x.read(A), b"dos")
    # One with access to that repository only shares the same cloud.
    repo.granted = True; z.join(REPO); z.ok(); eq(z.read(A), b"dos")
    # Signing in again: same console, same repository.
    cfg, n = (x.sd / "server.txt").read_text(), len(repo.log); eq(x.run("github-todo", "x"), OK); eq(((x.sd / "server.txt").read_text(), len(repo.log)), (cfg, n))
    # It gets renamed: no second one is created behind the user's back. If it is public, it isn't used.
    repo.name = "ana/otro"; eq(x.run("github-todo", "x"), 51); repo.name = REPO
    repo.private = False; eq(x.run("github-todo", "x"), 52); repo.private = True; eq(len(repo.log), n)
    # It is created but the response is lost: it is found, not repeated.
    del gh.repos[REPO]; lost = [1]
    def once(path):
        if path.startswith("POST /user/repos") and lost[0]: lost[0] = 0; return "swallow"
    gh.before = once; r = z.run("github-todo", "z"); r = r and z.run("github-todo", "z"); eq((r, lost[0], len(gh.repos)), (OK, 0, 2), z.out)
    gh.shutdown()
    # The name 0.4.0 used: it is found, not repeated. Once renamed to the new one, it is still the same console.
    gh = GitHub(Repo(OLD, granted=False)); x, y = (Console(gh, n) for n in ("Salón", "Viaje")); at = lambda c: (c.sd / "server.txt").read_text().split()
    eq((x.run("github-todo", "Salón"), y.run("github-todo", "Viaje")), (OK, OK), x.out + y.out); eq((list(gh.repos), at(x)[1]), ([OLD], OLD))
    x.select(A); x.write(A, b"uno"); x.ok(); y.ok(); repo = gh.repos[OLD]; n = len(repo.log)
    repo.name = REPO; gh.repos[REPO] = repo; eq(x.run("github-todo", "Salón"), OK, x.out); eq((at(x)[1], len(repo.log)), (REPO, n))
    x.write(A, b"dos"); x.ok(); eq((y.run("github-todo", "Viaje"), len(gh.repos)), (OK, 2)); y.ok(); eq(y.read(A), b"dos"); eq(len(repo.log), n + 1)
    gh.shutdown()


def comeback():
    """The SD card died: the same console comes back empty, says who it was and gets everything back."""
    gh, repo, old, other = world(); new, last = Console(gh, "Nueva"), Console(gh, "Otra")
    ident = lambda c: (c.sd / "server.txt").read_text().split()[3]
    lines = lambda k: [l.split() for l in repo.files["index.txt"].decode().split("\n") if l.startswith(k + " ")]
    old.join(); other.join(); n = len(repo.log); hw = "00112233aabbccdd"
    old.api("POST", "/v1/me", f"{hx('Majora')} new3dsxl-majora"); old.api("POST", "/v1/hw", hw); old.api("POST", "/v1/hw", hw); eq(len(repo.log), n + 2)
    for bad in ("xx", hw + "0", hw.upper()): old.api("POST", "/v1/hw", bad, want=400)
    old.api("POST", "/v1/library", f"{A} 1 {hx('Zelda')}\n{B} 1 {hx('Mario')}\n")
    old.select(A, B); old.write(A, b"zelda"); old.write(B, b"mario"); old.ok(); eq([l[6:] for l in lines("d")], [[hw], []])
    new.join(); d = [l.split() for l in new.api("GET", "/v1/overview").decode().split("\n") if l.startswith("d ")]
    eq([(i[1], i[5]) for i in d], [(ident(old), hw), (ident(other), "-"), (ident(new), "-")])
    new.api("POST", "/v1/adopt", ident(new), want=400); new.api("POST", "/v1/adopt", hw, want=409)
    # Another console saves in between, and then the answer is lost: done once, and only once.
    n, steps = len(repo.log), [1, 1]
    def before(path):
        if path != "POST /graphql": return
        if steps[0]: steps[0] = 0; gh.before = None; other.select(C); other.write(C, b"otra"); other.ok(); gh.before = before
        elif steps[1]: steps[1] = 0; return "swallow"
    gh.lock = __import__("contextlib").nullcontext()
    gh.before = before; new.api("POST", "/v1/adopt", ident(old)); gh.before = None
    eq((steps, [m for m in repo.log[n:] if "recovered" in m]), ([0, 0], ["Console recovered: Majora"]))
    eq({(l[2], l[3], l[4]) for l in lines("d")}, {(ident(new), "Majora", "new3dsxl-majora"), (ident(other), "Viaje", "-")})
    other.api("POST", "/v1/adopt", ident(old), want=409)
    new.ok(); eq((new.read(A), new.read(B), new.selected()), (b"zelda", b"mario", sorted([A, B, C])))
    old.write(A, b"tarde"); eq(old.sync() % 100, AUTH); new.ok(); eq(new.read(A), b"zelda")
    # The number it leaves free goes to the next console, without the games the old one had.
    last.join(); g = [l.split() for l in last.api("GET", "/v1/overview").decode().split("\n") if l.startswith("g ")]
    eq({l[11] for l in g if l[1] in (A, B)}, {"-"}); gh.shutdown()


def removing():
    """A console is removed from another one: it signs itself out, and nothing else changes."""
    gh, repo, old, other = world(); third = Console(gh, "Tercera")
    ident = lambda c: (c.sd / "server.txt").read_text().split()[3]
    lines = lambda k: [l.split() for l in repo.files["index.txt"].decode().split("\n") if l.startswith(k + " ")]
    signed = lambda c: ((c.sd / "server.txt").exists(), (c.sd / "github.txt").exists())
    old.join(); other.join(); a, b = ident(old), ident(other)
    old.api("POST", "/v1/library", f"{A} 1 {hx('Zelda')}\n"); old.select(A); old.write(A, b"zelda"); old.ok(); other.ok(); eq(other.read(A), b"zelda")
    for bad in ("", "xx", a + "0", "G" * 16): other.api("POST", "/v1/remove", bad, want=400)
    n = len(repo.log); other.api("POST", "/v1/remove", "0123456789abcdef"); eq(len(repo.log), n, "nobody to remove")
    config = (old.sd / "server.txt").read_text(), (old.sd / "github.txt").read_text()
    other.api("POST", "/v1/remove", a); other.api("POST", "/v1/remove", a); eq(len(repo.log), n + 1, "once")
    eq(([l[2] for l in lines("d")], lines("x")), ([b], [["x", a]]))
    # It finds out on its own. What it hadn't uploaded isn't, and stays where it was.
    old.write(A, b"sin subir"); eq(signed(old), (True, True)); eq(old.sync() % 100, AUTH); eq(signed(old), (False, False))
    eq(old.read(A), b"sin subir"); other.ok(); eq(other.read(A), b"zelda"); eq(signed(other), (True, True))
    # The app finds it out the same way, and a removed one can't remove the others.
    for f, t in zip(("server.txt", "github.txt"), config): (old.sd / f).write_text(t)
    (old.root / "body").write_text(b); eq(old.run("api", "POST", "/v1/remove", str(old.root / "body")) % 100, AUTH); eq((signed(old), [l[2] for l in lines("d")]), ((False, False), [b]))
    # It can come back, as a new one, and the number it left free has no games from before.
    old.join(); assert ident(old) != a; g = [l.split() for l in other.api("GET", "/v1/overview").decode().split("\n") if l.startswith("g ")]
    eq([l[11] for l in g if l[1] == A], ["-"])
    eq(signed(old), (True, True))
    # Not being in the list isn't enough to sign out: GitHub may be showing an old one.
    third.join(); new = repo.files["index.txt"]
    repo.add({**repo.files, "index.txt": b"".join(l for l in new.splitlines(True) if ident(third).encode() not in l)}, "old")
    eq(third.sync() % 100, AUTH); eq(signed(third), (True, True))
    repo.add({**repo.files, "index.txt": new}, "new"); third.ok()
    # Signing out here: it leaves the list, with no mark.
    c = ident(third); third.api("POST", "/v1/remove", c); eq((c in str(lines("d")), c in str(lines("x"))), (False, False))
    # The marks don't pile up.
    for i in range(20):
        c = Console(gh, f"n{i}"); c.join(); other.api("POST", "/v1/remove", ident(c))
    eq(len(lines("x")), 16); eq(lines("x")[-1], ["x", ident(c)]); eq(c.sync() % 100, AUTH); eq(signed(c), (False, False))
    gh.shutdown()


def many():
    """Four consoles registering at once, each uploading its own."""
    gh = GitHub(Repo(REPO)); cs = [Console(gh, f"C{i}") for i in range(4)]; tids = [A, B, C, "0004000000033600"]
    with ThreadPoolExecutor(4) as ex:
        list(ex.map(lambda c: c.join(), cs))
        for c, t in zip(cs, tids): c.select(t); c.write(t, t.encode())
        for _ in range(3): list(ex.map(lambda c: c.sync(), cs))
    for c in cs: c.ok()
    for c in cs: c.ok(); eq([c.read(t) for t in tids], [t.encode() for t in tids], c.out)
    eq(len({l.split()[1] for l in gh.repos[REPO].files["index.txt"].decode().split("\n") if l.startswith("d ")}), 4)
    gh.shutdown()


def luma():
    """The weekly look for a new Luma: it works, it doesn't, there is no way to know."""
    gh, _, x, y = world()
    TREE, DAY = "541c9d885262942652aa57da029421d836745927", 86400
    seen = lambda c: struct.unpack("<%dI" % ((c.sd / "luma.ok").stat().st_size // 4), (c.sd / "luma.ok").read_bytes()) if (c.sd / "luma.ok").exists() else ()
    def look(c, asked, last, news=None, **env):
        n = len(gh.requests); eq(c.run("luma", **env), 0, c.out)
        eq(len(gh.requests) - n, asked, c.out); assert f"LAST {last}" in c.out, c.out
        eq(re.findall(r"NEWS 3 (\w+)", c.out), [news] if news else [], c.out)
    look(x, 1, "0D050000"); eq(seen(x), ())                       # nothing new
    look(x, 0, "0D050000", SIM_CLOCK=6 * DAY)                     # and not again until next week
    gh.lumaLatest, gh.luma = "v13.6", {"13.6": TREE}
    look(x, 2, "0D060000", SIM_CLOCK=8 * DAY); eq(seen(x), (1305, 0x0D060000))
    look(x, 1, "0D060000", SIM_CLOCK=16 * DAY)                    # known already: only whether there is another one
    gh.lumaLatest = "v13.6.1"; gh.luma["13.6.1"] = TREE
    look(x, 2, "0D060100", SIM_CLOCK=24 * DAY); eq(seen(x), (1305, 0x0D060000, 1305, 0x0D060100), "the one it is running isn't lost")
    gh.lumaLatest = "v14.0"; gh.luma["14.0"] = "3" * 40
    look(x, 2, "0D060100", "0E000000", SIM_CLOCK=32 * DAY); eq(len(seen(x)), 4)
    look(x, 1, "0D060100", SIM_CLOCK=40 * DAY)                    # said only once
    look(x, 1, "0D060100")                                        # the clock has been put back
    # When GitHub doesn't answer, or answers something else, nothing is decided, and it is asked again the next day.
    gh.lumaLatest = "v13.6"
    for bad in (403, 500):
        gh.before = lambda what: bad
        look(y, 1, "0D050000", SIM_CLOCK=(bad - 400) * DAY); look(y, 0, "0D050000", SIM_CLOCK=(bad - 400) * DAY + DAY // 2)
    gh.before = lambda what: 403 if "contents" in what else None
    look(y, 2, "0D050000", SIM_CLOCK=102 * DAY); eq(seen(y), ())
    gh.before, gh.lumaLatest = None, "nightly"
    look(y, 1, "0D050000", SIM_CLOCK=104 * DAY)
    gh.lumaLatest = "v13.6"
    look(y, 2, "0D060000", SIM_CLOCK=106 * DAY)
    # Only the last sixteen are kept.
    (y.sd / "luma.ok").write_bytes(struct.pack("<32I", *[w for i in range(16) for w in (1305, 0x0D060100 + (i << 8))]))
    gh.lumaLatest = "v13.7"; gh.luma["13.7"] = TREE
    look(y, 2, "0D070000", SIM_CLOCK=114 * DAY); eq((len(seen(y)), seen(y)[1], seen(y)[-1]), (32, 0x0D060200, 0x0D070000))
    gh.shutdown()


def reports():
    """The report of a problem: what it carries, what it hides, and that the same console doesn't open many."""
    gh = GitHub(Repo(REPO)); x = Console(gh, "Salón"); eq(x.run("report", "R"), NOT_PAIRED)
    eq(x.run("github-todo", "Salón"), OK, x.out); token = (x.sd / "github.txt").read_text().split()[1]; about = "Resume 9.9.9, 2DS"
    repo = (x.sd / "server.txt").read_text(); mine = next(r for r in gh.repos if r in repo)
    log = "".join(f'2026-12-31 08:00:00 linea {i} "Salón" C:\\x\n' for i in range(3000)) + f"```\nBearer {token} en {mine}\n"
    (x.sd / "log.txt").write_bytes(log.encode() + b"mal \xc3\n\x01\x00fin\n"); (x.sd / "log.old.txt").write_text("ANTERIOR\n")
    (x.sd / "red.txt").write_text("hora 1 | ac: estado 3 | ip 0A01A8C0 | servidor casa.example.org:8380 tls 1: dns 2 | web: 204\n"); (x.sd / "modulo.txt").write_text("1 empezar\n")
    def send(*want): eq((x.run("report", about), x.out.split()[-3:]), (OK, ["report", *want]), x.out)
    send("201", "1"); title, body = gh.issues[0]; eq(title, "Report: " + about)
    for s in ('linea 2999 "Salón" C:\\x\n', "'''\nBearer *** en ***\n", "mal ?\n  fin\n", "| ip *** | servidor *** tls 1: dns 2", "**modulo.txt**\n```text\n1 empezar", f"**{about}**"):
        assert s in body, (s, body[-900:])
    for s in (token, token[4:], mine, "0A01A8C0", "casa.example", "8380", "ANTERIOR", "linea 0 "): assert s not in body, s
    eq(body.count("```"), 6); assert "**log.txt**\n```text\n2026-12-31 08:00:00 linea" in body, "it starts at the beginning of a line"
    # Again: in the same issue, unless it is another version or the issue is gone.
    (x.sd / "log.txt").write_text("corto\n"); send("201", "1"); eq((len(gh.issues), len(gh.issues[0])), (1, 3))
    assert "ANTERIOR" in gh.issues[0][2] and "corto" in gh.issues[0][2]
    about = "Resume 9.9.10, 2DS"; send("201", "2"); gh.issues.clear(); send("201", "1"); eq(gh.issues[0][0], "Report: " + about)
    # Nothing to tell, no answer, and an access that is only for one repository.
    for n in ("log.txt", "log.old.txt", "red.txt", "modulo.txt"): (x.sd / n).unlink()
    send("201", "1"); eq(gh.issues[0][-1], f"**{about}**\n\nSent from the console. Luma plugins: none.")
    n = len(gh.issues[0]); gh.before = lambda what: "swallow" if "issues" in what else None
    eq(x.run("report", about), NET); gh.before = None; eq(len(gh.issues[0]), n + 1, "not sent twice")
    y = Console(gh, "Viaje"); y.join(); eq((y.run("report", about), y.out.split()[-3:], len(gh.issues)), (OK, ["report", "403", "0"], 1))
    gh.shutdown()


def updates():
    """The app changes itself (app/source/update.c): only to something newer than 0.9.9, and whole."""
    gh = GitHub(); x = Console(gh, "Salon"); app, cia, old = x.root / "3ds/Resume.3dsx", x.root / "installed.cia", b"the old one"
    files = {"cia": os.urandom(150_001), "3dsx": os.urandom(90_000)}
    def publish(version, release="v1.0.0"):
        gh.assets = {(release, f"Resume.{n}"): d for n, d in files.items()}
        gh.latest = {"3ds": f"version {version}\nrelease {release}\n" + "".join(f"{hashlib.sha256(d).hexdigest()}  Resume.{n}\n" for n, d in files.items()), "linux": "version 99.0.0\n"}
    def go(how, *want, code=OK, done=False):
        app.write_bytes(old); cia.unlink(missing_ok=True)
        r = x.run("update", how)
        eq([l for l in x.out.splitlines() if l.startswith(("look ", "get "))], list(want), x.out)
        if code is not None: eq(r, code, x.out)
        eq((app.read_bytes() == (files["3dsx"] if done and how == "3dsx" else old), cia.exists()), (True, done and how == "cia"), (how, want))
        if cia.exists(): eq(cia.read_bytes() == files["cia"], True)
        eq(sorted(p.name for p in app.parent.iterdir()) + [p.name for p in (*x.sd.glob("update*"), *x.root.glob("installing*"))], ["Resume.3dsx", "SaveSync"], "nothing left behind")
    real = (Path(__file__).parents[1] / "metadata/3ds.txt").read_text()
    eq(bool(re.fullmatch(r"version \d+\.\d+\.\d+\nrelease [0-9a-z.-]{1,47}\n[0-9a-f]{64}  Resume\.cia\n[0-9a-f]{64}  Resume\.3dsx\n", real)), True, "the one that is published from here")
    go("cia", "look 0 404 .")
    for v in ("0.9.9", "0.9.8", "0.8.10", "0.0.99"): publish(v); go("cia", "look 0 200 .")
    for v in ("0.9.10", "0.10.0", "1.0.0"):  # the release may have another number: it can be for every program
        publish(v, "v3.2.1")
        for how, d in files.items(): go(how, f"look 0 200 {v}.", f"get 200 {len(d)}", done=True)
    gh.latest["3ds"] = gh.latest["3ds"].replace("\n", "\r\n"); go("cia", "look 0 200 1.0.0.", "get 200 150001", done=True)
    # Badly written: nothing is offered.
    for a, b in (("version", "versions"), ("1.0.0", "1.0"), ("v3.2.1", "../../otro"), ("v3.2.1", ""), ("release v3.2.1\n", ""), ("Resume.cia", "Otro.cia")):
        publish("1.0.0", "v3.2.1"); gh.latest["3ds"] = gh.latest["3ds"].replace(a, b, 1); go("cia", f"look {PROTO} 200 .", code=PROTO)
    gh.latest["3ds"] += "x" * 3000; eq(x.run("update", "cia") != OK and " 1.0.0." not in x.out, True, x.out)
    # Damaged, missing or cut halfway: the one that was there stays.
    for how, d in files.items():
        name = ("v1.0.0", f"Resume.{how}")
        publish("1.0.0"); gh.assets[name] = d[:-1] + bytes([d[-1] ^ 1]); go(how, "look 0 200 1.0.0.", f"get 200 {len(d)}", code=PROTO)
        publish("1.0.0"); del gh.assets[name]; go(how, "look 0 200 1.0.0.", "get 404 0")
        publish("1.0.0"); gh.before = lambda p: "cut" if "/asset/" in p else None; go(how, "look 0 200 1.0.0.", "get 302 0", code=NET); gh.before = None
    gh.shutdown()


t0 = time.time()
with ThreadPoolExecutor(8) as pool:
    jobs = [pool.submit(f) for f in (basics, tokens, races, pieces, slow, moments, account, big, moving, automatic, comeback, removing, many, public, luma, reports, updates)]
    for j in jobs:
        if j.exception(): traceback.print_exception(j.exception())
    done = [j.result() for j in jobs]
print(f"github: OK ({passed} checks, {done[2]} power cuts, {time.time() - t0:.0f} s)")
shutil.rmtree(TMP)
