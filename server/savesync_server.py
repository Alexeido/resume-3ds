#!/usr/bin/env python3
"""The Resume server. Only uses Python's standard library (3.9+).

  savesync_server.py adduser NAME       creates a user (asks for the password)
  savesync_server.py passwd NAME        changes the password
  savesync_server.py code NAME          generates a code to pair a console
  savesync_server.py serve [--host 0.0.0.0] [--port 8380] [--tunnel-port 8381]

Data goes in --data (or SAVESYNC_DATA), ./data by default.

Console protocol: HTTP with every request and every response signed with
HMAC-SHA256. The console's key never travels: both sides derive it from the pairing
code. Encryption is up to the tunnel (HTTPS); on the local network it is in the clear,
and an eavesdropper can see the saves, but not impersonate anyone or alter them.

--tunnel-port is a second port just for cloudflared. There, and only there, the
CF-Connecting-IP header is trusted: on the other one anybody could make it up.
"""
import argparse
import calendar
import getpass
import hashlib
import hmac
import html
import ipaddress
import itertools
import json
import os
import re
import secrets
import sqlite3
import struct
import sys
import threading
import time
import zlib
from http.cookies import SimpleCookie
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import parse_qs, quote, urlsplit
from urllib.request import urlopen

import qr

MAX_SAVE = 64 * 1024 * 1024
MAX_SMALL = 128 * 1024
MAX_GAMES = 256
MAX_ICONS = 256 * 1024
KEEP_VERSIONS = 30  # plus the pinned ones, which never expire
MAX_PINNED = 50
MAX_LIBRARY = 1500
ICON_REC = 8 + 48 * 48 * 2
DESIGN_RE = re.compile(r"[a-z0-9-]{1,30}\Z")
try:  # the console pictures; without the file the panel works just the same, minus the pictures
    DESIGNS = json.loads(Path(__file__).with_name("consoles.json").read_text())
except OSError:
    DESIGNS = {}
try:  # the web page in other languages; the Spanish is in the code
    TEXTS = json.loads(Path(__file__).with_name("texts.json").read_text())
except OSError:
    TEXTS = {}
try:
    LOGO = Path(__file__).with_name("logo.svg").read_text().strip()
except OSError:
    LOGO = "Resume"
CODE_TTL = 15 * 60
NONCE_TTL = 15 * 60
WEB_TTL = 12 * 3600
CODE_CHARS = "23456789ABCDEFGHJKLMNPQRSTUVWXYZ"  # no 0/O or 1/I
TID_RE = re.compile(r"00040000[0-9A-F]{8}\Z")

SCHEMA = """
CREATE TABLE IF NOT EXISTS users(id INTEGER PRIMARY KEY, name TEXT UNIQUE NOT NULL,
  pw TEXT NOT NULL, acct TEXT NOT NULL);
CREATE TABLE IF NOT EXISTS devices(id TEXT PRIMARY KEY, user_id INTEGER NOT NULL,
  name TEXT NOT NULL, key BLOB NOT NULL, created INTEGER NOT NULL, seen INTEGER NOT NULL);
CREATE TABLE IF NOT EXISTS codes(code TEXT PRIMARY KEY, user_id INTEGER NOT NULL, expires INTEGER NOT NULL);
CREATE TABLE IF NOT EXISTS games(user_id INTEGER NOT NULL, tid TEXT NOT NULL, name TEXT NOT NULL,
  selected INTEGER NOT NULL, PRIMARY KEY(user_id, tid));
CREATE TABLE IF NOT EXISTS versions(user_id INTEGER NOT NULL, tid TEXT NOT NULL, version INTEGER NOT NULL,
  digest TEXT NOT NULL, sha TEXT NOT NULL, size INTEGER NOT NULL, device TEXT NOT NULL,
  created INTEGER NOT NULL, pinned INTEGER NOT NULL DEFAULT 0,
  dev_id TEXT NOT NULL DEFAULT '', design TEXT NOT NULL DEFAULT '', saved INTEGER NOT NULL DEFAULT 0,
  PRIMARY KEY(user_id, tid, version));
CREATE TABLE IF NOT EXISTS library(device TEXT NOT NULL, tid TEXT NOT NULL, has_save INTEGER NOT NULL,
  PRIMARY KEY(device, tid));
CREATE TABLE IF NOT EXISTS icons(user_id INTEGER NOT NULL, tid TEXT NOT NULL, data BLOB NOT NULL, PRIMARY KEY(user_id, tid));
"""


class Reject(Exception):
    def __init__(self, status, text):
        super().__init__(text)
        self.status, self.text = status, text


def mac(key, *parts):
    return hmac.new(key, "\n".join(str(p) for p in parts).encode(), hashlib.sha256)


def hash_password(pw, salt=None):
    salt = salt or secrets.token_bytes(16)
    h = hashlib.scrypt(pw.encode(), salt=salt, n=1 << 14, r=8, p=1)
    return f"{salt.hex()}:{h.hex()}"


def check_password(pw, stored):
    return hmac.compare_digest(hash_password(pw, bytes.fromhex(stored.split(":")[0])), stored)


def clean_name(s, limit):
    return "".join(c for c in s if c.isprintable()).strip()[:limit]


def local(t):
    """Seconds since 1970 in local time. 0 stays 0: unknown."""
    return calendar.timegm(time.localtime(t)) if t else 0


def console_clock(q):
    """How to turn a real date into the time a console's clock would say, whatever it is set to. If it is
    about a time zone, exactly that. Versions before 0.3 don't say what time they have: the server's zone."""
    now = q.get("now", [""])[0]
    if not re.fullmatch(r"\d{1,10}", now):
        return local
    off = int(now) - int(time.time())
    zone = round(off / 900) * 900
    off = zone if abs(off - zone) < 120 else off
    return lambda t: max(1, t + off) if t else 0


def real_time(saved, q):
    """When it was saved, in real time: by the console's clock, how long ago it was."""
    now = q.get("now", [""])[0]
    if not saved:
        return 0
    if re.fullmatch(r"\d{1,10}", now):
        return max(1, int(time.time()) - max(0, int(now) - saved))
    return int(time.mktime((*time.gmtime(saved)[:8], -1)))  # before 0.3: in the server's zone


def icon_png(data):
    """3DS icon (RGB565 in 8x8 blocks, Morton order) to PNG."""
    px = struct.unpack("<2304H", data)
    rows = bytearray()
    for y in range(48):
        rows.append(0)
        for x in range(48):
            m = sum((x >> b & 1) << 2 * b | (y >> b & 1) << 2 * b + 1 for b in range(3))
            v = px[(y // 8 * 6 + x // 8) * 64 + m]
            rows += bytes(((v >> 11) * 255 // 31, (v >> 5 & 63) * 255 // 63, (v & 31) * 255 // 31))
    chunk = lambda k, d: struct.pack(">I", len(d)) + k + d + struct.pack(">I", zlib.crc32(k + d))
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 48, 48, 8, 2, 0, 0, 0)) + \
        chunk(b"IDAT", zlib.compress(bytes(rows))) + chunk(b"IEND", b"")


def pack_digest(data, tid):
    """Validates a package's structure and returns its fingerprint (see common/pack.c)."""
    if len(data) < 32 or data[:4] != b"SSPK" or struct.unpack_from("<I", data, 4)[0] != 1:
        raise ValueError("cabecera")
    if "%016X" % struct.unpack_from("<Q", data, 8)[0] != tid:
        raise ValueError("title id")
    pos, total = 32, 0
    while True:
        kind, _, plen, size = struct.unpack_from("<BBHI", data, pos)
        end = pos + 8 + plen + size
        if end > len(data):
            raise ValueError("cortado")
        if kind == 0:
            if plen or size or end != len(data):
                raise ValueError("final")
            return "%064x" % total
        if kind not in (1, 2) or plen < 4 or plen % 2 or (kind == 2 and size):
            raise ValueError("entrada")
        total ^= int.from_bytes(hashlib.sha256(memoryview(data)[pos:end]).digest(), "big")
        pos = end


class Store:
    def __init__(self, root):
        self.root = Path(root)
        self.root.mkdir(parents=True, exist_ok=True, mode=0o700)
        self.lock = threading.RLock()
        self.db = sqlite3.connect(self.root / "savesync.db", check_same_thread=False, timeout=15)
        self.db.row_factory = sqlite3.Row
        os.chmod(self.root / "savesync.db", 0o600)
        self.db.execute("PRAGMA synchronous=FULL")
        self.db.executescript(SCHEMA)
        for table, column, kind in (("versions", "pinned", "INTEGER NOT NULL DEFAULT 0"), ("versions", "dev_id", "TEXT NOT NULL DEFAULT ''"),
                                    ("versions", "design", "TEXT NOT NULL DEFAULT ''"), ("versions", "saved", "INTEGER NOT NULL DEFAULT 0"),
                                    ("devices", "design", "TEXT NOT NULL DEFAULT ''"), ("devices", "hw", "TEXT NOT NULL DEFAULT ''"),
                                    ("devices", "prev", "TEXT NOT NULL DEFAULT ''")):
            if column not in [c["name"] for c in self.db.execute(f"PRAGMA table_info({table})")]:
                self.run(f"ALTER TABLE {table} ADD COLUMN {column} {kind}")
        with self.lock, self.db:
            if self.db.execute("PRAGMA user_version").fetchone()[0] < 1:  # save dates used to be in local time
                for r in self.db.execute("SELECT rowid, saved FROM versions WHERE saved>0").fetchall():
                    self.db.execute("UPDATE versions SET saved=? WHERE rowid=?", (real_time(r["saved"], {}), r["rowid"]))
                self.db.execute("PRAGMA user_version=1")

    def one(self, sql, *args):
        with self.lock:
            return self.db.execute(sql, args).fetchone()

    def all(self, sql, *args):
        with self.lock:
            return self.db.execute(sql, args).fetchall()

    def run(self, sql, *args):
        with self.lock, self.db:
            return self.db.execute(sql, args).rowcount

    # ---- users and consoles ----

    def add_user(self, name, pw):
        self.run("INSERT INTO users(name,pw,acct) VALUES(?,?,?)", name, hash_password(pw), secrets.token_hex(8))

    def new_code(self, user_id):
        code = "".join(secrets.choice(CODE_CHARS) for _ in range(12))
        self.run("DELETE FROM codes WHERE expires<?", int(time.time()))
        self.run("INSERT INTO codes VALUES(?,?,?)", code, user_id, int(time.time()) + CODE_TTL)
        return code

    def pair(self, cn, name_hex, sent):
        with self.lock, self.db:
            now = int(time.time())
            for row in self.db.execute("SELECT * FROM codes WHERE expires>=?", (now,)).fetchall():
                ck = row["code"].encode()
                if not hmac.compare_digest(mac(ck, "pair", cn, name_hex).hexdigest(), sent):
                    continue
                self.db.execute("DELETE FROM codes WHERE code=?", (row["code"],))
                user = self.db.execute("SELECT * FROM users WHERE id=?", (row["user_id"],)).fetchone()
                dev, sn = secrets.token_hex(8), secrets.token_hex(16)
                name = clean_name(bytes.fromhex(name_hex).decode("utf-8", "replace"), 20) or "3DS"
                self.db.execute("INSERT INTO devices(id,user_id,name,key,created,seen) VALUES(?,?,?,?,?,?)",
                                (dev, user["id"], name, mac(ck, "key", cn, sn, dev).digest(), now, now))
                proof = mac(ck, "paired", cn, sn, dev, user["acct"]).hexdigest()
                return f"{dev} {user['acct']} {sn} {proof}\n"
        raise Reject(403, "codigo incorrecto o caducado")

    def set_device(self, dev_id, name, design):
        self.run("UPDATE devices SET name=?, design=? WHERE id=?", name, design, dev_id)

    def adopt(self, dev, old_id):
        """This console is one that was already in the account (wiped SD card, replacement...): it takes
        over its name, picture and history, and the old entry can't sign in any more. False = no such console."""
        with self.lock, self.db:
            me = self.db.execute("SELECT * FROM devices WHERE id=?", (dev["id"],)).fetchone()
            if me and me["prev"] == old_id:  # the console didn't get the first answer
                return True
            old = self.db.execute("SELECT * FROM devices WHERE id=? AND user_id=?", (old_id, dev["user_id"])).fetchone()
            if not me or not old or old["id"] == me["id"]:
                return False
            self.db.execute("UPDATE devices SET name=?, design=?, created=?, prev=? WHERE id=?",
                            (old["name"], old["design"], old["created"], old["id"], me["id"]))
            self.db.execute("UPDATE versions SET dev_id=? WHERE user_id=? AND dev_id=?", (me["id"], dev["user_id"], old["id"]))
            self.db.execute("DELETE FROM library WHERE device=?", (old["id"],))
            self.db.execute("DELETE FROM devices WHERE id=?", (old["id"],))
            return True

    def remove(self, user_id, dev_id):
        """Its key goes with it: from this moment it can neither read nor save. Its saves stay."""
        with self.lock, self.db:
            if self.db.execute("DELETE FROM devices WHERE id=? AND user_id=?", (dev_id, user_id)).rowcount:
                self.db.execute("DELETE FROM library WHERE device=?", (dev_id,))

    def set_library(self, dev, text):
        """What a console has installed: "TITLEID 0|1 name_in_hex" per line."""
        rows = []
        for line in text.splitlines()[:MAX_LIBRARY]:
            tid, has, name_hex = line.split(" ")
            if not TID_RE.match(tid) or has not in ("0", "1"):
                raise ValueError("linea")
            rows.append((tid, int(has), clean_name(bytes.fromhex(name_hex).decode("utf-8", "replace"), 80)))
        with self.lock, self.db:
            self.db.execute("DELETE FROM library WHERE device=?", (dev["id"],))
            for tid, has, name in rows:
                self.db.execute("INSERT OR REPLACE INTO library VALUES(?,?,?)", (dev["id"], tid, has))
                self.db.execute("INSERT INTO games VALUES(?,?,?,0) ON CONFLICT(user_id,tid) DO UPDATE SET "
                                "name=CASE name WHEN '' THEN excluded.name ELSE name END", (dev["user_id"], tid, name))

    def put_icons(self, user_id, data):
        """Bundles of Title ID (8 bytes) + 48x48 RGB565 icon, just as it is on the console."""
        if not data or len(data) % ICON_REC:
            raise Reject(400, "iconos")
        with self.lock, self.db:
            for i in range(0, len(data), ICON_REC):
                tid = "%016X" % struct.unpack_from("<Q", data, i)[0]
                if not TID_RE.match(tid) or not self.db.execute("SELECT 1 FROM games WHERE user_id=? AND tid=?", (user_id, tid)).fetchone():
                    raise Reject(400, "iconos")
                self.db.execute("INSERT OR REPLACE INTO icons VALUES(?,?,?)", (user_id, tid, data[i + 8:i + ICON_REC]))

    def get_icons(self, user_id, tids):
        out = []
        for tid in tids:
            row = TID_RE.match(tid) and self.one("SELECT data FROM icons WHERE user_id=? AND tid=?", user_id, tid)
            if row:
                out.append(struct.pack("<Q", int(tid, 16)) + row["data"])
        return b"".join(out)

    def overview(self, user_id, clock=local):
        """Everything the app shows about the account: consoles and games, installed here or not."""
        hx = lambda s: (s or "").encode().hex() or "-"
        devices = self.all("SELECT * FROM devices WHERE user_id=? ORDER BY created, rowid", user_id)
        out = [f"t {clock(int(time.time()))}\n"]
        out += [f"d {d['id']} {hx(d['name'])} {d['design'] or '-'} {clock(d['seen'])} {d['hw'] or '-'}\n" for d in devices]
        where = {}
        for i, d in enumerate(devices):
            for r in self.all("SELECT tid FROM library WHERE device=?", d["id"]):
                where.setdefault(r["tid"], []).append(str(i))
        icons = {r["tid"] for r in self.all("SELECT tid FROM icons WHERE user_id=?", user_id)}
        for g in self.games(user_id):
            if not (g["selected"] or g["version"] or g["tid"] in where):
                continue
            out.append(f"g {g['tid']} {g['selected']} {int(g['tid'] in icons)} {g['version'] or 0} {clock(g['created'] or 0)} "
                       f"{clock(g['saved'] or 0)} {g['size'] or 0} {g['dev_id'] or '-'} {hx(g['device'])} {g['design'] or '-'} "
                       f"{','.join(where.get(g['tid'], [])) or '-'} {hx(g['name'])}\n")
        return "".join(out) + "end\n"

    # ---- saves ----

    def blob(self, user_id, tid, version):
        return self.root / "saves" / str(user_id) / tid / f"{version:08d}.sspk"

    def apply_ops(self, user_id, text):
        with self.lock, self.db:
            for line in text.splitlines():
                op, _, name_hex = line[1:].partition(" ")
                if line[:1] not in "+-" or not TID_RE.match(op):
                    raise Reject(400, "operacion")
                on = line[0] == "+"
                name = clean_name(bytes.fromhex(name_hex).decode("utf-8", "replace"), 80)
                self.db.execute(
                    "INSERT INTO games VALUES(?,?,?,?) ON CONFLICT(user_id,tid) DO UPDATE SET "
                    "selected=excluded.selected, name=CASE excluded.name WHEN '' THEN name ELSE excluded.name END",
                    (user_id, op, name, on))
            n = self.db.execute("SELECT COUNT(*) FROM games WHERE user_id=? AND selected=1", (user_id,)).fetchone()[0]
            if n > MAX_GAMES:
                raise Reject(400, "demasiados juegos")

    def games(self, user_id):
        return self.all("""SELECT g.tid, g.name, g.selected, v.version, v.digest, v.size, v.device, v.created, v.dev_id, v.saved,
              COALESCE(NULLIF(d.design,''), v.design) design
            FROM games g LEFT JOIN versions v ON v.user_id=g.user_id AND v.tid=g.tid AND v.version=
              (SELECT MAX(version) FROM versions WHERE user_id=g.user_id AND tid=g.tid)
            LEFT JOIN devices d ON d.id=v.dev_id
            WHERE g.user_id=? ORDER BY g.selected DESC, g.name, g.tid""", user_id)

    def state_text(self, user_id):
        out = []
        for g in self.games(user_id):
            if g["selected"]:
                dev = (g["device"] or "").encode().hex() or "-"
                out.append(f"{g['tid']} {g['version'] or 0} {g['digest'] or '0' * 64} {g['size'] or 0} {dev}\n")
        return "".join(out) + "end\n"

    def put_save(self, user_id, tid, parent, digest, data, device, dev_id="", design="", saved=0):
        """Adds a version only if `parent` is still the latest. None = conflict."""
        try:
            real = pack_digest(data, tid)
        except (ValueError, struct.error):
            raise Reject(400, "paquete danado") from None
        if real != digest:
            raise Reject(400, "la huella no coincide")
        with self.lock:
            last = self.one("SELECT MAX(version) v FROM versions WHERE user_id=? AND tid=?", user_id, tid)["v"] or 0
            if last != parent:
                return None
            path = self.blob(user_id, tid, last + 1)
            path.parent.mkdir(parents=True, exist_ok=True, mode=0o700)
            tmp = path.with_suffix(".tmp")
            with open(tmp, "wb") as f:
                f.write(data)
                f.flush()
                os.fsync(f.fileno())
            os.replace(tmp, path)
            with self.db:
                self.db.execute("INSERT OR IGNORE INTO games VALUES(?,?,'',0)", (user_id, tid))
                self.db.execute("INSERT INTO versions(user_id,tid,version,digest,sha,size,device,created,dev_id,design,saved) "
                                "VALUES(?,?,?,?,?,?,?,?,?,?,?)",
                                (user_id, tid, last + 1, digest, hashlib.sha256(data).hexdigest(), len(data),
                                 device, int(time.time()), dev_id, design, saved))
            old = self.all("SELECT version FROM versions WHERE user_id=? AND tid=? AND pinned=0 "
                           "ORDER BY version DESC LIMIT -1 OFFSET ?", user_id, tid, KEEP_VERSIONS)
            for row in old:
                self.run("DELETE FROM versions WHERE user_id=? AND tid=? AND version=?", user_id, tid, row["version"])
                self.blob(user_id, tid, row["version"]).unlink(missing_ok=True)
            return last + 1

    def get_save(self, user_id, tid, version):
        row = self.one("SELECT sha FROM versions WHERE user_id=? AND tid=? AND version=?", user_id, tid, version)
        if not row:
            raise Reject(404, "no existe")
        data = self.blob(user_id, tid, version).read_bytes()
        if hashlib.sha256(data).hexdigest() != row["sha"]:
            raise Reject(500, "la copia guardada en el servidor esta danada")
        return data

    def promote(self, user_id, tid, version, dev=None, parent=None):
        """Goes back to an old version by creating a new one, deleting nothing. None = conflict."""
        with self.lock:
            data = self.get_save(user_id, tid, version)
            last = self.one("SELECT MAX(version) v FROM versions WHERE user_id=? AND tid=?", user_id, tid)["v"]
            if parent not in (None, last):
                return None
            if version == last:
                raise Reject(400, "ya es la actual")
            old = self.one("SELECT saved FROM versions WHERE user_id=? AND tid=? AND version=?", user_id, tid, version)
            by, dev_id, design = (dev["name"], dev["id"], dev["design"]) if dev else ("web", "", "")
            return self.put_save(user_id, tid, last, pack_digest(data, tid), data, f"{by} (v{version})", dev_id, design, old["saved"])

    def pin(self, user_id, tid, version, on):
        with self.lock:
            n = self.one("SELECT COUNT(*) n FROM versions WHERE user_id=? AND tid=? AND pinned=1", user_id, tid)["n"]
            if on and n >= MAX_PINNED:
                raise Reject(409, "demasiadas fijadas")
            if not self.run("UPDATE versions SET pinned=? WHERE user_id=? AND tid=? AND version=?", on, user_id, tid, version):
                raise Reject(404, "no existe")

    def history(self, user_id, tid):
        # The console's current picture; if the console is gone, the one it had back then.
        return self.all("""SELECT v.version, v.created, v.size, v.pinned, v.device, v.saved, COALESCE(NULLIF(d.design,''), v.design) design
            FROM versions v LEFT JOIN devices d ON d.id=v.dev_id WHERE v.user_id=? AND v.tid=? ORDER BY v.version DESC""", user_id, tid)

    def history_text(self, user_id, tid, clock=local):
        # The console knows nothing about time zones: it is sent the dates in its own time.
        out = [f"{v['version']} {clock(v['created'])} {v['size']} {v['pinned']} {v['device'].encode().hex() or '-'} "
               f"{v['design'] or '-'} {clock(v['saved'])}\n" for v in self.history(user_id, tid)[:MAX_PINNED + KEEP_VERSIONS]]
        return "".join(out) + "end\n"


class Limiter:
    """Slows down repeated password or code attempts per IP address."""

    def __init__(self, limit=10, window=300):
        self.limit, self.window, self.hits, self.lock = limit, window, {}, threading.Lock()

    def check(self, ip):
        with self.lock:
            now = time.time()
            if len(self.hits) > 10000:
                self.hits.clear()
            self.hits[ip] = [t for t in self.hits.get(ip, []) if now - t < self.window]
            if len(self.hits[ip]) >= self.limit:
                raise Reject(429, "demasiados intentos, espera unos minutos")

    def fail(self, ip):
        with self.lock:
            self.hits.setdefault(ip, []).append(time.time())


def is_lan(host):
    try:
        return not ipaddress.ip_address(host).is_global
    except ValueError:
        return "." not in host or host.endswith(".local")


_quick = [0, ""]


def quick_tunnel():
    """The address of the Cloudflare test tunnel, which changes on its own. "" if there is none."""
    if time.time() - _quick[0] > 20:
        try:
            with urlopen(f"http://{os.environ.get('SAVESYNC_QUICK', 'quick:20241')}/quicktunnel", timeout=2) as r:
                host = json.load(r).get("hostname", "")
        except (OSError, ValueError, AttributeError):
            host = ""
        _quick[:] = time.time(), host if re.fullmatch(r"[A-Za-z0-9.-]{1,63}", host) else ""
    return _quick[1]


def public_address(host=""):
    """What the console has to use. host: how whoever is looking at the web page got in."""
    fixed = os.environ.get("SAVESYNC_URL", "").strip().rstrip("/")
    if fixed:
        return fixed.removeprefix("https://")
    if not re.fullmatch(r"[A-Za-z0-9.:\-]{1,80}", host):
        host = ""
    name = host.split(":")[0]
    if host and not is_lan(name):
        return host
    if quick_tunnel():
        return quick_tunnel()
    return "" if name in ("", "localhost") or name.startswith("127.") else host.removesuffix(":8380")


def pair_text(addr, code):
    """What the QR code carries (see pollScan in app/source/main.c)."""
    return f"savesync:{addr}#{code}"


class Server(ThreadingHTTPServer):
    daemon_threads = True

    def __init__(self, addr, store, shared=None):
        super().__init__(addr, Handler)
        self.store = store
        self.tunnel = shared is not None
        # Both ports share sessions and limits.
        self.nonces, self.web, self.state_lock, self.limiter, self.pw_lock = \
            shared.shared() if shared else ({}, {}, threading.Lock(), Limiter(), threading.Semaphore(2))

    def shared(self):
        return self.nonces, self.web, self.state_lock, self.limiter, self.pw_lock


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    server_version = "SaveSync"
    sys_version = ""
    timeout = 120  # more than the 90 s cloudflared keeps a connection

    def log_message(self, fmt, *args):
        line = (fmt % args).encode("ascii", "backslashreplace").decode()
        sys.stderr.write(f"{time.strftime('%H:%M:%S')} {self.ip} {line}\n")

    @property
    def ip(self):
        if self.server.tunnel:
            try:
                return str(ipaddress.ip_address(self.headers["CF-Connecting-IP"]))
            except (AttributeError, KeyError, TypeError, ValueError):
                pass
        return self.client_address[0]

    @property
    def store(self):
        return self.server.store

    # ---- shared ----

    def body(self, limit):
        try:
            n = int(self.headers.get("Content-Length", "0"))
        except ValueError:
            raise Reject(400, "longitud") from None
        if self.headers.get("Transfer-Encoding"):
            raise Reject(411, "falta la longitud")
        if n < 0 or n > limit:
            raise Reject(413, "demasiado grande")
        data = self.rfile.read(n)
        self.pending = False
        if len(data) != n:
            raise Reject(400, "cuerpo incompleto")
        return data

    def reply(self, status, data, ctype="text/plain; charset=utf-8", headers=()):
        if isinstance(data, str):
            data = data.encode()
        self.send_response(status)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(data)))
        # If the body hasn't been read, what remains in the connection is not another request.
        if self.pending or self.close_connection:
            self.close_connection = True
            self.send_header("Connection", "close")
        self.send_header("X-Content-Type-Options", "nosniff")
        for k, v in headers:
            self.send_header(k, v)
        self.end_headers()
        self.wfile.write(data)

    def handle_any(self):
        self.pending = bool(self.headers.get("Transfer-Encoding")) or self.headers.get("Content-Length", "0") != "0"
        try:
            if self.path.startswith("/v1/"):
                self.api()
            else:
                self.web()
        except Reject as e:
            self.reply(e.status, e.text + "\n")
        except (ConnectionError, TimeoutError):
            self.close_connection = True
        except Exception as e:  # noqa: BLE001 - a broken request must not bring anything down
            self.log_message("ERROR %r", e)
            self.close_connection = True
            try:
                self.reply(500, "error interno\n")
            except OSError:
                pass

    do_GET = do_POST = handle_any

    # ---- consoles ----

    def api(self):
        ip = self.ip
        if self.path == "/v1/pair" and self.command == "POST":
            self.server.limiter.check(ip)
            parts = self.body(1024).decode("ascii", "replace").split()
            if len(parts) != 3 or not re.fullmatch(r"[0-9a-f]{32}", parts[0]) or \
                    not re.fullmatch(r"([0-9a-f]{2}){1,60}", parts[1]):
                raise Reject(400, "peticion")
            try:
                self.reply(200, self.store.pair(*parts))
            except Reject:
                self.server.limiter.fail(ip)
                raise
            return
        if self.path == "/v1/hello" and self.command == "POST":
            parts = self.body(256).decode("ascii", "replace").split()
            if len(parts) != 2 or not re.fullmatch(r"[0-9a-f]{32}", parts[1]) or \
                    not self.store.one("SELECT 1 FROM devices WHERE id=?", parts[0]):
                raise Reject(401, "consola desconocida")
            sn, now = secrets.token_hex(16), time.time()
            with self.server.state_lock:
                n = self.server.nonces
                for k in [k for k, v in n.items() if v["expires"] < now]:
                    del n[k]
                while len(n) >= 2000:
                    del n[next(iter(n))]
                n[sn] = {"device": parts[0], "cn": parts[1], "count": 0, "expires": now + NONCE_TTL}
            self.reply(200, sn + "\n")
            return
        self.signed()

    def signed(self):
        h = self.headers
        sn, sha = h.get("X-SS-Nonce", ""), h.get("X-SS-SHA256", "")
        count = int(h.get("X-SS-Count", "0")) if h.get("X-SS-Count", "0").isdigit() else 0
        with self.server.state_lock:
            nonce = self.server.nonces.get(sn)
        dev = nonce and self.store.one("SELECT * FROM devices WHERE id=?", nonce["device"])
        if not dev or nonce["expires"] < time.time():
            raise Reject(401, "sesion")
        want = mac(dev["key"], "Q", nonce["cn"], sn, count, self.command, self.path, sha).hexdigest()
        if not hmac.compare_digest(want, h.get("X-SS-MAC", "")):
            raise Reject(401, "firma")
        with self.server.state_lock:  # each number works only once
            if count <= nonce["count"]:
                raise Reject(401, "repetida")
            nonce["count"] = count
        data = self.body(MAX_SAVE)
        if hashlib.sha256(data).hexdigest() != sha:
            raise Reject(400, "cuerpo alterado")
        self.store.run("UPDATE devices SET seen=? WHERE id=?", int(time.time()), dev["id"])
        try:
            status, out = self.route(dev, data)
        except Reject as e:
            status, out = e.status, (e.text + "\n").encode()
        out_sha = hashlib.sha256(out).hexdigest()
        sig = mac(dev["key"], "A", nonce["cn"], sn, count, status, out_sha).hexdigest()
        self.reply(status, out, "application/octet-stream", [("Cache-Control", "no-store"), ("X-SS-SHA256", out_sha), ("X-SS-MAC", sig)])

    def route(self, dev, data):
        url = urlsplit(self.path)
        if self.command == "POST" and url.path == "/v1/sync":
            if len(data) > MAX_SMALL:
                raise Reject(413, "demasiado grande")
            try:
                self.store.apply_ops(dev["user_id"], data.decode("ascii"))
            except ValueError:
                raise Reject(400, "operacion") from None
            return 200, self.store.state_text(dev["user_id"]).encode()
        m = re.fullmatch(r"/v1/save/([0-9A-F]{16})(?:/(\d{1,9}))?", url.path)
        if m and TID_RE.match(m[1]):
            if self.command == "GET" and m[2]:
                return 200, self.store.get_save(dev["user_id"], m[1], int(m[2]))
            q = parse_qs(url.query)
            parent, digest = q.get("parent", [""])[0], q.get("digest", [""])[0]
            saved = q.get("saved", ["0"])[0]
            saved = int(saved) if re.fullmatch(r"\d{1,10}", saved) else 0
            if self.command == "POST" and not m[2] and re.fullmatch(r"\d{1,9}", parent):
                v = self.store.put_save(dev["user_id"], m[1], int(parent), digest, data, dev["name"], dev["id"], dev["design"], real_time(saved, q))
                return (200, f"{v}\n".encode()) if v else (409, b"conflicto\n")
        m = re.fullmatch(r"/v1/(history|restore|pin)/([0-9A-F]{16})(?:/(\d{1,9}))?", url.path)
        if m and TID_RE.match(m[2]):
            what, tid, uid = m[1], m[2], dev["user_id"]
            if what == "history" and self.command == "GET" and not m[3]:
                return 200, self.store.history_text(uid, tid, console_clock(parse_qs(url.query))).encode()
            q = parse_qs(url.query)
            if what == "pin" and self.command == "POST" and m[3] and q.get("on") in (["0"], ["1"]):
                self.store.pin(uid, tid, int(m[3]), int(q["on"][0]))
                return 200, b"ok\n"
            parent = q.get("parent", [""])[0]
            if what == "restore" and self.command == "POST" and m[3] and re.fullmatch(r"\d{1,9}", parent):
                v = self.store.promote(uid, tid, int(m[3]), dev, int(parent))
                return (200, f"{v}\n".encode()) if v else (409, b"conflicto\n")
        if url.path == "/v1/overview" and self.command == "GET":
            return 200, self.store.overview(dev["user_id"], console_clock(parse_qs(url.query))).encode()
        if self.command == "POST" and url.path in ("/v1/library", "/v1/icons", "/v1/icons/get", "/v1/me"):
            if len(data) > MAX_ICONS:
                raise Reject(413, "demasiado grande")
            try:
                if url.path == "/v1/library":
                    self.store.set_library(dev, data.decode("ascii"))
                elif url.path == "/v1/icons":
                    self.store.put_icons(dev["user_id"], data)
                elif url.path == "/v1/icons/get":
                    return 200, self.store.get_icons(dev["user_id"], data.decode("ascii").split()[:32])
                else:
                    name_hex, design = data.decode("ascii").split()
                    name = clean_name(bytes.fromhex(name_hex).decode("utf-8", "replace"), 20)
                    if not name or not DESIGN_RE.match(design):
                        raise ValueError("nombre")
                    self.store.set_device(dev["id"], name, design)
            except ValueError:
                raise Reject(400, "peticion") from None
            return 200, b"ok\n"
        if self.command == "POST" and url.path in ("/v1/hw", "/v1/adopt", "/v1/remove"):
            word = data.decode("ascii", "replace")
            if not re.fullmatch(r"[0-9a-f]{16}", word):
                raise Reject(400, "peticion")
            if url.path == "/v1/hw":  # a fingerprint of the hardware, to recognise it if it ever comes back empty
                self.store.run("UPDATE devices SET hw=? WHERE id=?", word, dev["id"])
            elif url.path == "/v1/remove":
                self.store.remove(dev["user_id"], word)
            elif not self.store.adopt(dev, word):
                raise Reject(409, "esa consola ya no esta")
            return 200, b"ok\n"
        if url.path == "/v1/whoami" and self.command == "GET":
            user = self.store.one("SELECT name FROM users WHERE id=?", dev["user_id"])
            return 200, f"{user['name'].encode().hex()} {dev['name'].encode().hex()}\n".encode()
        raise Reject(404, "no existe")

    # ---- web panel ----

    def lang(self):
        """The first one of the browser's that there is a translation for; if none, English."""
        for part in self.headers.get("Accept-Language", "es").lower().split(","):
            code = part.split(";")[0].strip()[:2]
            if code == "es" or code in TEXTS:
                return code
        return "en"

    def t(self, text):
        return TEXTS.get(self.lang(), {}).get(text, text)

    def when(self, t):
        return time.strftime("%Y-%m-%d %H:%M" if self.lang() in ("en", "ja") else "%d/%m/%Y %H:%M", time.localtime(t))

    def login_form(self):
        return f"""<h1>{LOGO}</h1><br><section><form method="post" action="/entrar">
<label>{self.t("Usuario")} <input name="user" autocomplete="username" required></label>
<label>{self.t("Contraseña")} <input type="password" name="pw" autocomplete="current-password" required></label>
<button class="main">{self.t("Entrar")}</button></form></section>"""

    def session(self):
        c = SimpleCookie(self.headers.get("Cookie", ""))
        token = c["ss"].value if "ss" in c else ""
        with self.server.state_lock:
            s = self.server.web.get(token)
            if s and s["expires"] > time.time():
                return s
        return None

    def page(self, title, inner, status=200, headers=()):
        doc = (f'<!doctype html><html lang="{self.lang()}"><meta charset="utf-8"><title>{html.escape(title)}</title>'
               '<meta name="viewport" content="width=device-width,initial-scale=1"><style>' + CSS +
               f"</style><main>{inner}</main></html>")
        csp = "default-src 'none'; img-src 'self'; style-src 'unsafe-inline'; form-action 'self'; frame-ancestors 'none'"
        self.reply(status, doc, "text/html; charset=utf-8",
                   [("Content-Security-Policy", csp), ("Cache-Control", "no-store"),
                    ("Referrer-Policy", "no-referrer"), *headers])

    def redirect(self, to, headers=()):
        self.reply(303, "", headers=[("Location", to), *headers])

    def web(self):
        url, s = urlsplit(self.path), self.session()
        if self.command == "GET" and url.path == "/salud":
            return self.reply(200, "ok\n")
        if self.command == "POST":
            form = {k: v[0] for k, v in parse_qs(self.body(MAX_SMALL).decode("utf-8", "replace")).items()}
            if url.path == "/entrar":
                return self.login(form)
            if not s:
                return self.redirect("/")
            if not hmac.compare_digest(form.get("csrf", "").encode(), s["csrf"].encode()):
                raise Reject(403, "formulario caducado")
            return self.action(url.path, form, s)
        if not s:
            if url.path != "/":
                return self.redirect("/")
            return self.page(self.t("Entrar"), self.login_form())
        if url.path == "/":
            return self.home(s)
        m = re.fullmatch(r"/juego/([0-9A-F]{16})", url.path)
        if m and TID_RE.match(m[1]):
            return self.game(s, m[1])
        m = re.fullmatch(r"/icono/([0-9A-F]{16})", url.path)
        if m:
            row = self.store.one("SELECT data FROM icons WHERE user_id=? AND tid=?", s["user"], m[1])
            if not row:
                raise Reject(404, "no existe")
            return self.reply(200, icon_png(row["data"]), "image/png", [("Cache-Control", "private, max-age=86400")])
        m = re.fullmatch(r"/bajar/([0-9A-F]{16})/(\d{1,9})", url.path)
        if m and TID_RE.match(m[1]):
            data = self.store.get_save(s["user"], m[1], int(m[2]))
            return self.reply(200, data, "application/octet-stream",
                              [("Content-Disposition", f'attachment; filename="{m[1]}-v{m[2]}.sspk"')])
        raise Reject(404, "no existe")

    def login(self, form):
        ip = self.ip
        self.server.limiter.check(ip)
        user = self.store.one("SELECT * FROM users WHERE name=?", form.get("user", ""))
        # With a user that doesn't exist it is computed all the same, so as not to reveal which ones do.
        with self.server.pw_lock:  # checking a password takes 16 MB: two at a time
            ok = check_password(form.get("pw", "")[:1024], user["pw"] if user else DUMMY_PW)
        if not user or not ok:
            self.server.limiter.fail(ip)
            return self.page(self.t("Entrar"), f'<p class="bad">{self.t("Usuario o contraseña incorrectos.")}</p>' + self.login_form(), 403)
        token = secrets.token_urlsafe(32)
        with self.server.state_lock:
            now = time.time()
            for k in [k for k, v in self.server.web.items() if v["expires"] < now]:
                del self.server.web[k]
            self.server.web[token] = {"user": user["id"], "name": user["name"], "token": token,
                                      "csrf": secrets.token_urlsafe(24), "expires": now + WEB_TTL, "code": None}
        secure = "; Secure" if self.server.tunnel and self.headers.get("X-Forwarded-Proto") == "https" else ""
        self.redirect("/", [("Set-Cookie", f"ss={token}; HttpOnly; SameSite=Strict; Path=/; Max-Age={WEB_TTL}{secure}")])

    def action(self, path, form, s):
        tid, uid = form.get("tid", ""), s["user"]
        if path == "/salir":
            with self.server.state_lock:
                self.server.web.pop(s["token"], None)
        elif path == "/codigo":
            s["code"] = self.store.new_code(uid)
        elif path == "/revocar":
            self.store.remove(uid, form.get("id", ""))
        elif path == "/quitar" and TID_RE.match(tid):
            self.store.run("UPDATE games SET selected=0 WHERE tid=? AND user_id=?", tid, uid)
        elif path == "/volver" and TID_RE.match(tid) and re.fullmatch(r"\d{1,9}", form.get("v", "")):
            self.store.promote(uid, tid, int(form["v"]))
            return self.redirect("/juego/" + quote(tid))
        elif path == "/fijar" and TID_RE.match(tid) and re.fullmatch(r"\d{1,9}", form.get("v", "")):
            self.store.pin(uid, tid, int(form["v"]), int(form.get("on") == "1"))
            return self.redirect("/juego/" + quote(tid))
        else:
            raise Reject(404, "no existe")
        self.redirect("/")

    def button(self, s, path, label, cls="", **fields):
        hidden = "".join(f'<input type="hidden" name="{k}" value="{html.escape(str(v))}">'
                         for k, v in {"csrf": s["csrf"], **fields}.items())
        return f'<form method="post" action="{path}">{hidden}<button class="{cls}">{label}</button></form>'

    def home(self, s):
        e, t = html.escape, self.t
        code, s["code"] = s["code"], None
        out = [f'<header><h1>{LOGO}</h1><div>{e(s["name"])} {self.button(s, "/salir", t("Salir"))}</div></header>']
        if code:
            addr = public_address(self.headers.get("Host", ""))
            pic = f'<div class="qr">{qr.svg(pair_text(addr, code))}</div>' if addr else ""
            how = f"<p>{t('En la 3DS, abre Resume y elige')} <strong>{t('Escanear el código QR')}</strong></p><p>{t('O escríbelo a mano:')}</p>" if addr else \
                f"<p>{t('Escribe este código en la app. Para ver también un QR, abre esta página con la dirección que usará la consola, no con localhost.')}</p>"
            where = f"<p>{t('Dirección')} <strong>{e(addr)}</strong></p>" if addr else ""
            out.append(f'<section class="pair">{pic}<div><h2>{t("Emparejar una consola")}</h2>{how}{where}'
                       f'<p class="code">{code[:4]}-{code[4:8]}-{code[8:]}</p><small>{t("Válido durante 15 minutos y para una sola consola.")}</small></div></section>')
        rows = [f"<tr><td class=pic>{drawing(d['design'])}<td><strong>{e(d['name'])}</strong>"
                f"<small>{e(t(DESIGNS.get(d['design'], {}).get('name', '')))}</small><td>{self.when(d['seen'])}<td>" + self.button(s, "/revocar", t("Quitar"), id=d["id"])
                for d in self.store.all("SELECT * FROM devices WHERE user_id=? ORDER BY name", s["user"])]
        out.append(f"<section><h2>{t('Consolas')}</h2>" + table(f"<th><th>{t('Nombre')}<th>{t('Última conexión')}<th>", rows, t("Todavía no hay ninguna.")) +
                   self.button(s, "/codigo", t("Emparejar una consola"), "main") + "</section>")
        rows = []
        icons = {r["tid"] for r in self.store.all("SELECT tid FROM icons WHERE user_id=?", s["user"])}
        for g in self.store.games(s["user"]):
            if not g["selected"] and not g["version"]:
                continue  # only installed on some console
            name = f'<a href="/juego/{g["tid"]}">{e(g["name"] or g["tid"])}</a>'
            pic = f'<img src="/icono/{g["tid"]}" alt="" width="40" height="40">' if g["tid"] in icons else ""
            last = f"{self.when(g['created'])}<small>{e(g['device'])}</small>" if g["version"] else t("Sin partida aún")
            act = self.button(s, "/quitar", t("Dejar de sincronizar"), tid=g["tid"]) if g["selected"] else f"<small>{t('No se sincroniza')}</small>"
            rows.append(f"<tr><td class=pic>{pic}<td>{name}<td>{last}<td>{act}")
        out.append(f"<section><h2>{t('Juegos')}</h2>" + table(f"<th><th>{t('Juego')}<th>{t('Última partida')}<th>", rows, t("Márcalos desde la app de la 3DS.")) + "</section>")
        self.page("Resume", "".join(out))

    def game(self, s, tid):
        e, t = html.escape, self.t
        g = self.store.one("SELECT * FROM games WHERE user_id=? AND tid=?", s["user"], tid)
        if not g:
            raise Reject(404, "no existe")
        rows = []
        for i, v in enumerate(self.store.history(s["user"], tid)):
            act = f"<strong>{t('Actual')}</strong>" if i == 0 else self.button(s, "/volver", t("Volver a esta"), tid=tid, v=v["version"])
            pin = self.button(s, "/fijar", t("Dejar de fijar") if v["pinned"] else t("Fijar"), tid=tid, v=v["version"], on=0 if v["pinned"] else 1)
            rows.append(f"<tr{' class=pinned' if v['pinned'] else ''}><td class=pic>{drawing(v['design'])}<td>{self.when(v['created'])}<small>v{v['version']} · {e(v['device'])} · "
                        f'{v["size"] // 1024} KB</small><td>{act}<td>{pin}<td><a href="/bajar/{tid}/{v["version"]}">{t("Descargar")}</a>')
        self.page(g["name"] or tid, f'<header><h1>{e(g["name"] or tid)}</h1><a href="/">{t("Volver")}</a></header><section>'
                  f"<p>{t('Se guardan las %d últimas partidas. Las que fijes no caducan.') % KEEP_VERSIONS}</p>" +
                  table(f"<th><th>{t('Partida')}<th><th><th>", rows, t("Sin partidas.")) + "</section>")


_drawn = itertools.count()


def drawing(design):
    return DESIGNS[design]["svg"].replace("cID", f"c{next(_drawn)}_") if design in DESIGNS else ""


def table(head, rows, empty):
    return f"<table><tr>{head}</tr>{''.join(rows)}</table>" if rows else f"<p>{empty}</p>"


CSS = """
:root{color-scheme:light dark;--bg:#eef3f8;--card:#fff;--ink:#1f2a3a;--dim:#5d6b7e;--line:#dbe4ee;--main:#0b74c4;--warn:#c43d2f}
@media(prefers-color-scheme:dark){:root{--bg:#141a22;--card:#1e2631;--ink:#e8eef5;--dim:#9aa8ba;--line:#313c4a;--main:#5db3f0;--warn:#f08a7c}}
*{box-sizing:border-box}body{font:16px/1.5 system-ui,sans-serif;margin:0;padding:1.5rem 1rem;background:var(--bg);color:var(--ink)}
main{max-width:46rem;margin:auto}h1{font-size:1.4rem;margin:0}.logo{height:1.9rem;display:block}h2{font-size:1.05rem;margin:0 0 .5rem}a{color:var(--main)}
header{display:flex;justify-content:space-between;align-items:center;gap:1rem;margin-bottom:1rem}
section{background:var(--card);border-radius:14px;padding:1.1rem 1.25rem;margin-bottom:1rem;overflow-x:auto}
table{width:100%;border-collapse:collapse;margin-bottom:.9rem}th{font-size:.8rem;color:var(--dim);font-weight:600}
td,th{text-align:left;padding:.55rem .75rem .55rem 0;border-bottom:1px solid var(--line);vertical-align:middle}
td.pic{width:3.4rem}.pic svg{width:44px;height:44px;display:block}.pic img{border-radius:8px;display:block}
.pair{display:flex;flex-wrap:wrap;gap:1.25rem;align-items:center}.pair>div:last-child{flex:1 1 15rem}.pair p{margin:.35rem 0}
.qr{flex:0 1 21rem;min-width:15rem}.qr svg{display:block;width:100%;border-radius:10px}strong{overflow-wrap:anywhere}
small{display:block;color:var(--dim)}.pinned td:first-child{border-left:4px solid var(--main);padding-left:.75rem}
form{display:inline}button{font:inherit;padding:.35rem .8rem;border-radius:9px;border:1px solid var(--line);background:none;color:inherit;cursor:pointer}
button:hover,button:focus-visible{border-color:var(--main)}button.main{background:var(--main);border-color:var(--main);color:var(--card)}
.code{font:600 1.5rem ui-monospace,monospace;letter-spacing:.04em;margin:.4rem 0}.bad{color:var(--warn)}label{display:block;margin:.8rem 0}
input:not([type=hidden]){display:block;width:100%;font:inherit;padding:.5rem;border-radius:9px;border:1px solid var(--line);background:var(--bg);color:inherit}
"""
DUMMY_PW = hash_password(secrets.token_hex(8))


def ask_password():
    if not sys.stdin.isatty():
        return sys.stdin.readline().rstrip("\n")
    pw = getpass.getpass("Contraseña: ")
    if pw != getpass.getpass("Repítela: "):
        sys.exit("No coinciden.")
    return pw


def main():
    p = argparse.ArgumentParser(description="Servidor de Resume")
    p.add_argument("--data", default=os.environ.get("SAVESYNC_DATA", "data"))
    sub = p.add_subparsers(dest="cmd", required=True)
    for c in ("adduser", "passwd", "code"):
        sub.add_parser(c).add_argument("name")
    srv = sub.add_parser("serve")
    srv.add_argument("--host", default="0.0.0.0")
    srv.add_argument("--port", type=int, default=8380)
    srv.add_argument("--tunnel-port", type=int, help="puerto aparte para cloudflared")
    a = p.parse_args()
    store = Store(a.data)

    if a.cmd == "serve":
        if not store.one("SELECT 1 FROM users"):
            print("Aviso: no hay usuarios. Crea uno con: savesync_server.py adduser NOMBRE", flush=True)
        server = Server((a.host, a.port), store)
        if a.tunnel_port is not None:
            tunnel = Server((a.host, a.tunnel_port), store, shared=server)
            threading.Thread(target=tunnel.serve_forever, daemon=True).start()
            print(f"Tunel en {a.host}:{tunnel.server_address[1]}", flush=True)
        print(f"Escuchando en {a.host}:{server.server_address[1]}", flush=True)
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            pass
        return
    user = store.one("SELECT * FROM users WHERE name=?", a.name)
    if a.cmd == "adduser":
        if user:
            sys.exit("Ese usuario ya existe.")
        pw = ask_password()
        if len(pw) < 8:
            sys.exit("La contraseña debe tener al menos 8 caracteres.")
        store.add_user(a.name, pw)
        print("Usuario creado.")
        return
    if not user:
        sys.exit("No existe ese usuario.")
    if a.cmd == "passwd":
        pw = ask_password()
        if len(pw) < 8:
            sys.exit("La contraseña debe tener al menos 8 caracteres.")
        store.run("UPDATE users SET pw=? WHERE id=?", hash_password(pw), user["id"])
        print("Contraseña cambiada.")
    else:
        c = store.new_code(user["id"])
        print(f"{c[:4]}-{c[4:8]}-{c[8:]}")
        addr = public_address()
        if addr and sys.stdout.isatty():
            print(f"{addr}\n\n{qr.terminal(pair_text(addr, c))}")


if __name__ == "__main__":
    main()
