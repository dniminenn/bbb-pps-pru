#!/usr/bin/env python3
# Where the GPS pulse falls on the grandmaster's time, through the whole chain:
# eCAP capture -> K -> CPTS count -> Sync pairs. usage: ppsfit.py OUTDIR
# Needs sync.txt and pps.txt from cptslog.py.
import math, os, sys

d = sys.argv[1]
WRAP = 1 << 32

def s32(x):
    x %= WRAP
    return x - WRAP if x >= WRAP // 2 else x

sync = {}
for line in open(os.path.join(d, 'sync.txt')):
    p = [int(x) for x in line.split()]
    if len(p) >= 6:
        sync[p[0]] = (p[3] * 10**9 + p[4] + p[5], p[2])  # n -> (gm ns, cpts ticks)

def local(n0, ticks, rem):
    """Grandmaster time of a CPTS count near Sync pair n0, from the pairs around it."""
    pts = []
    base = None  # keeps the sums small enough for floating point
    for n in range(n0 - 8, n0 + 8):
        if n in sync:
            gm, ts = sync[n]
            if base is None:
                base = gm
            pts.append((s32(ts - ticks) * 4 - rem, gm - base))  # counter ns from the event, gm ns
    if len(pts) < 6:
        return None
    # a Sync held up in a switch arrives late (its grandmaster time is early
    # for its count): drop the worst pair and fit again, while one stands out
    while True:
        mx = sum(p[0] for p in pts) / len(pts)
        my = sum(p[1] for p in pts) / len(pts)
        sxx = sum((p[0] - mx) ** 2 for p in pts)
        b = sum((p[0] - mx) * (p[1] - my) for p in pts) / sxx
        res = [abs(p[1] - (my + b * (p[0] - mx))) for p in pts]
        i = max(range(len(res)), key=lambda j: res[j])
        if res[i] < 100 or len(pts) <= 6:
            break
        del pts[i]
    return base, my + b * (0 - mx), len(pts)

rows = []
for line in open(os.path.join(d, 'pps.txt')):
    p = [int(x) for x in line.split()]
    if len(p) == 8 and p[4] != 0:
        n, count, cap, det, k, cpts, rem, sync_n = p
        r = local(sync_n, cpts, rem)
        if r:
            base, off, used = r  # grandmaster ns: an integer plus a small float
            whole = base + int(off // 1)
            rows.append((count, whole, k, cap, off - off // 1))
if len(rows) < 5:
    sys.exit('%d usable pulses, too few' % len(rows))
frac = [((g + 500_000_000) % 10**9) - 500_000_000 + f for _, g, _, _, f in rows]
x = [r[0] for r in rows]
n = len(rows)
mx, my = sum(x) / n, sum(frac) / n
b = sum((a - mx) * (f - my) for a, f in zip(x, frac)) / sum((a - mx) ** 2 for a in x)
res = [f - (my + b * (a - mx)) for a, f in zip(x, frac)]
rms = lambda v: math.sqrt(sum(t * t for t in v) / len(v))
s = sorted(res)
core = s[len(s) // 20: len(s) - len(s) // 20]
print('%d pulses, counts %d..%d' % (n, x[0], x[-1]))
print('pulse on the grandmaster\'s second: mean %+.1f ns, drift %+.2f ns/s' % (my, b))
print('scatter about that line: %.1f ns RMS (%.1f ns without the outer 10%%), worst %.0f ns'
      % (rms(res), rms(core), max(abs(v) for v in res)))
ks = sorted(set(r[2] for r in rows))
print('K values seen: %d, spread %d ns' % (len(ks), s32(ks[-1] - ks[0]) if len(ks) > 1 else 0))
dc = [s32(rows[i + 1][3] - rows[i][3]) for i in range(n - 1) if rows[i + 1][0] == rows[i][0] + 1]
if dc:
    m = sum(dc) / len(dc)
    print('captures: %.1f ticks per pulse (%+.3f ppm), jitter %.1f ticks RMS'
          % (m, (m / 2e8 - 1) * 1e6, rms([v - m for v in dc])))
