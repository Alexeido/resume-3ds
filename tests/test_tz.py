"""Compares common/tz.c with the time zone database, hour by hour around the changes."""
import re, subprocess, sys
from datetime import datetime, timezone
from pathlib import Path
from zoneinfo import ZoneInfo

zones = re.findall(r'\{"([A-Za-z_/]+)", ', (Path(__file__).resolve().parent.parent / "common/tz.c").read_text())
start, end = (int(datetime(y, 1, 1, tzinfo=timezone.utc).timestamp()) for y in (2026, 2038))
ask, want = [], []
for z in zones:
    zi = ZoneInfo(z)
    off = lambda t: int(datetime.fromtimestamp(t, zi).utcoffset().total_seconds())
    ts = set(range(start, end, 86400 * 5 + 3600))
    prev = off(start)
    for t in range(start, end, 86400):
        if off(t) != prev:  # on the day of the change, every half hour and its edges
            for h in range(t - 86400, t + 1, 1800):
                ts |= {h - 1, h}
        prev = off(t)
    for t in sorted(ts):
        ask.append(f"{z} {t}"); want.append(off(t))
got = list(map(int, subprocess.run([sys.argv[1], "tz"], input="\n".join(ask), capture_output=True, text=True, check=True).stdout.split()))
bad = [(a, g, w) for a, g, w in zip(ask, got, want) if g != w]
assert len(got) == len(want) and not bad, (len(bad), bad[:5])
print(f"tz: OK ({len(zones)} cities, {len(ask)} instants)")
