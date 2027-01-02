"""What only a real Windows can say, or Wine: which game is open, a single instance, the background, and installing.
It changes this user's start menu and list of programs, and leaves them as they were: it is meant for CI.
Usage: test_windows.py resume.exe"""
import os, shutil, subprocess, sys, tempfile, time
from pathlib import Path
from test_pc_common import rom

WINE = [] if os.name == "nt" else ["wine"]
win = lambda p: f"Z:{p}" if WINE else str(p)
TMP = Path(tempfile.mkdtemp(prefix="resume win ñ "))
EXE = TMP / "Resume.exe"
shutil.copy(sys.argv[1], EXE)
DATA, ROAMING, LOCAL = TMP / "data", TMP / "roaming", TMP / "local"
USER = ROAMING / "Azahar"
ROMS = TMP / "juegos ñ"
for d in (DATA, USER / "sdmc", USER / "config", ROMS, LOCAL):
    d.mkdir(parents=True)
(USER / "config/qt-config.ini").write_text(f"[UI]\nPaths\\gamedirs\\1\\path={win(ROMS.as_posix())}\n", encoding="utf-8")
(ROMS / "x.cxi").write_bytes(rom("0004000000055D00", "X"))
(ROMS / "cosa.3dsx").write_bytes(b"3DSX" + bytes(5000))
ENV = {**os.environ, "RESUME_DATA": win(DATA), "RESUME_APPDATA": win(ROAMING), "RESUME_LOCALAPPDATA": win(LOCAL), "RESUME_NO_KEYRING": "1", "RESUME_SLOW": "1500", "RESUME_GH": "9"}
run = lambda *a, exe=EXE: subprocess.Popen([*WINE, exe, *a], env=ENV)
running = lambda: subprocess.run([*WINE, "tasklist", "/fi", "imagename eq Resume.exe", "/fo", "csv", "/nh"], capture_output=True, text=True, errors="replace").stdout.count("Resume.exe")


SEEN = []


def until(what, limit=30, every=0.3):
    end = time.time() + limit
    while not what():
        assert time.time() < end, (SEEN[-1:], log())
        time.sleep(every)


def log():
    f = DATA / "log.txt"
    return f.read_text(encoding="utf-8") if f.exists() else ""


def view(p):
    p.stdin.write("view\n")
    p.stdin.flush()
    out = []
    while (l := p.stdout.readline().strip()) != "end":
        assert l or p.poll() is None, log()
        out.append(l)
    SEEN.append(out[0])
    return out[0]


def main():
    # ---- Which game is open ----
    p = subprocess.Popen([*WINE, EXE, "test"], env=ENV, stdin=subprocess.PIPE, stdout=subprocess.PIPE, encoding="utf-8")
    assert "Azahar" in view(p)
    assert "sin emulador" not in log() and "Windows 1" in log(), log()
    emulator = TMP / "azahar.exe"
    shutil.copy(EXE, emulator)
    for f, want in ("x.cxi", f"games: {{{0x55D00 + (4 << 48)}}}, unsure: false"), ("cosa.3dsx", "games: {}, unsure: true"):
        e = run("hold", win(ROMS / f), exe=emulator)
        until(lambda: want in (v := view(p)) and "emulator: true" in v, every=4)  # it looks when nobody asks it anything
        subprocess.run([*WINE, "taskkill", "/f", "/im", "azahar.exe"], capture_output=True)
        e.wait(20)
        until(lambda: "emulator: false" in view(p), every=4)
    p.stdin.close()
    assert p.wait(25) == 0

    # ---- Only one; opening it again while in the background shows the window, and it closes when asked ----
    run("--background")
    until(lambda: "iniciado" in log().splitlines()[-1] and running() == 1)
    time.sleep(3)
    assert run("--background").wait(20) == 0
    assert running() == 1
    n = log().count("iniciado")
    # Impatient, also while one is leaving and the other hasn't begun: it still ends up being only one.
    more = [(time.sleep(0.25), run())[1] for _ in range(12)]
    for p in more:
        assert p.wait(20) == 0
    until(lambda: log().count("iniciado") == n + 1)  # it has become the one with the window
    time.sleep(3)
    assert running() == 1
    run("--quit").wait(20)
    until(lambda: running() == 0)

    # ---- Installing, over itself while it runs, and removing ----
    to, link = LOCAL / "Programs/Resume/Resume.exe", ROAMING / "Microsoft/Windows/Start Menu/Programs/Resume.lnk"
    listed = lambda: subprocess.run([*WINE, "reg", "query", r"HKCU\Software\Microsoft\Windows\CurrentVersion\Uninstall\Resume"], capture_output=True).returncode == 0
    starts = lambda: subprocess.run([*WINE, "reg", "query", r"HKCU\Software\Microsoft\Windows\CurrentVersion\Run", "/v", "Resume"], capture_output=True).returncode == 0
    assert run("install").wait(30) == 0
    assert to.read_bytes() == EXE.read_bytes() and link.stat().st_size > 100 and listed() and starts()
    run("--background", exe=to)
    until(lambda: running() == 1)
    time.sleep(3)
    with open(EXE, "ab") as f:
        f.write(b"another version")
    assert run("install").wait(30) == 0
    assert to.read_bytes() == EXE.read_bytes()
    assert run("uninstall", exe=to).wait(60) == 0, log()
    assert running() == 0 and not to.exists() and not link.exists() and not listed() and not starts()
    print("OK")


if __name__ == "__main__":
    try:
        main()
    finally:
        for n in ("Resume.exe", "azahar.exe"):
            subprocess.run([*WINE, "taskkill", "/f", "/im", n], capture_output=True)
        shutil.rmtree(TMP, ignore_errors=True)
