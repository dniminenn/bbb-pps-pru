#!/usr/bin/env python3
# Noise of the firmware's CPTS stamps against the grandmaster, from the files
# cptslog.py writes. usage: cptsfit.py OUTDIR
# The CPTS counter runs free, so the comparison removes a slow trend and
# reports what is left.
import math, os, sys

TICK_NS = 4
HELD_NS = 150  # later than its neighbours by this much: queued behind another frame
WRAP = 1 << 32

def load(path):
    rows = []
    for line in open(path):
        p = line.split()
        if len(p) >= 6:
            n, seq, ts, sec, ns, corr = map(int, p[:6])
            rows.append((sec * 10**9 + ns + corr, ts))
    return rows

def unwrap(rows):
    """Counter ticks made continuous, using the grandmaster's time to count the wraps."""
    out = []
    gm0, ts0 = rows[0]
    acc = 0
    prev_gm, prev_ts = gm0, ts0
    for gm, ts in rows:
        expect = (gm - prev_gm) // TICK_NS
        d = (ts - prev_ts) % WRAP
        d += round((expect - d) / WRAP) * WRAP
        acc += d
        prev_gm, prev_ts = gm, ts
        out.append((gm - gm0, acc * TICK_NS - (gm - gm0)))  # (time, counter minus grandmaster), ns
    return out

def rms(v):
    return math.sqrt(sum(x * x for x in v) / len(v)) if v else float('nan')

def fit_line(pts):
    n = len(pts)
    mx = sum(p[0] for p in pts) / n
    my = sum(p[1] for p in pts) / n
    sxx = sum((p[0] - mx) ** 2 for p in pts)
    b = sum((p[0] - mx) * (p[1] - my) for p in pts) / sxx if sxx else 0.0
    return b, my - b * mx

def report(name, rows):
    if len(rows) < 5:
        print('%s: %d pairs, too few' % (name, len(rows)))
        return None
    pts = unwrap(rows)
    total = len(pts)
    # each point against the mean of its two neighbours: immune to slow drift
    def local(p):
        return [p[i][1] - (p[i - 1][1] + (p[i + 1][1] - p[i - 1][1]) * (p[i][0] - p[i - 1][0])
                           / (p[i + 1][0] - p[i - 1][0])) for i in range(1, len(p) - 1)]
    # A frame held in a switch queue arrives late and stands out alone: take
    # those out one at a time, worst first.
    held = []
    while len(pts) > 5:
        loc = local(pts)
        i = max(range(len(loc)), key=lambda j: abs(loc[j]))
        if abs(loc[i]) < HELD_NS:
            break
        held.append(abs(loc[i]))
        del pts[i + 1]
    loc = local(pts)
    b, a = fit_line(pts)
    res = [y - (a + b * x) for x, y in pts]
    print('%s: %d pairs over %.0f s' % (name, total, pts[-1][0] / 1e9))
    print('  rate offset of the counter      %+.3f ppm' % (b * 1e6))
    print('  held up on the way              %d pairs, by %.0f to %.0f us'
          % (len(held), min(held) / 1e3, max(held) / 1e3) if held else '  held up on the way              none')
    print('  the rest, per stamp             %.1f ns RMS against neighbours, worst %.0f ns'
          % (rms(loc) / math.sqrt(1.5), max(abs(v) for v in loc)))
    print('  the rest, to one straight line  %.1f ns RMS' % rms(res))
    return pts, (a, b)

d = sys.argv[1]
rs = load(os.path.join(d, 'sync.txt'))
rd = load(os.path.join(d, 'dreq.txt'))
s = report('receive (Sync arrival against Follow_Up time)', rs)
t = report('transmit (Delay_Req departure against Delay_Resp time)', rd)
if s and t:
    # both series on one time axis and one unwrapped counter: redo jointly
    allrows = sorted([(g, c, 0) for g, c in rs] + [(g, c, 1) for g, c in rd])
    pts = unwrap([(g, c) for g, c, _ in allrows])
    ys = [(p, k) for p, (_, _, k) in zip(pts, allrows)]
    sy = [p for p, k in ys if k == 0]
    dy = [p for p, k in ys if k == 1]
    # path delay: half the gap between the two series, each Delay_Req against the Syncs around it
    gaps = []
    j = 0
    for x, y in dy:
        while j + 1 < len(sy) and sy[j + 1][0] < x:
            j += 1
        if j + 1 < len(sy) and sy[j][0] <= x <= sy[j + 1][0]:
            (x0, y0), (x1, y1) = sy[j], sy[j + 1]
            ysync = y0 + (y1 - y0) * (x - x0) / (x1 - x0)
            gaps.append((ysync - y) / 2)
    if gaps:
        med = sorted(gaps)[len(gaps) // 2]
        good = [g for g in gaps if abs(g - med) < HELD_NS]
        m = sum(good) / len(good)
        print('path delay, uncorrected: mean %.1f ns, scatter %.1f ns RMS, %d of %d samples'
              % (m, rms([g - m for g in good]), len(good), len(gaps)))
