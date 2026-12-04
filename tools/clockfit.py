#!/usr/bin/env python3
# The firmware's own clock against the grandmaster, from the rows cptslog.py
# writes once the clock is locked. usage: clockfit.py OUTDIR [TAI_MINUS_UTC]
# Sync rows give t1 (grandmaster) and t2 (ours); Delay_Req rows t3 (ours) and
# t4 (grandmaster). offset = ((t2 - t1) - (t4 - t3)) / 2, as PTP defines it.
import math, os, sys

d = sys.argv[1]
TAI_UTC = int(sys.argv[2]) if len(sys.argv) > 2 else 37
NTP_EPOCH = 2208988800
HELD_NS = 150

def load(name):
    rows = []
    for line in open(os.path.join(d, name)):
        p = [int(x) for x in line.split()]
        if len(p) == 8 and p[6]:
            gm = p[3] * 10**9 + p[4] + p[5]
            ours = (p[6] - NTP_EPOCH + TAI_UTC) * 10**9 + (p[7] * 10**9 >> 32)
            rows.append((gm, ours - gm))
    return rows

def rms(v):
    return math.sqrt(sum(x * x for x in v) / len(v)) if v else float('nan')

def clean(rows):
    """Drop rows that stand out from their neighbours: frames held in a queue."""
    rows = list(rows)
    held = 0
    while len(rows) > 5:
        loc = [rows[i][1] - (rows[i - 1][1] + rows[i + 1][1]) / 2 for i in range(1, len(rows) - 1)]
        i = max(range(len(loc)), key=lambda j: abs(loc[j]))
        if abs(loc[i]) < HELD_NS:
            break
        del rows[i + 1]
        held += 1
    return rows, held

def show(name, rows):
    if len(rows) < 5:
        print('%s: %d rows with the clock locked, too few' % (name, len(rows)))
        return None
    c, held = clean(rows)
    v = [y for _, y in c]
    m = sum(v) / len(v)
    print('%s: %d rows, %d held up; mean %+.1f ns, scatter %.1f ns RMS, range %+.0f..%+.0f'
          % (name, len(rows), held, m, rms([x - m for x in v]), min(v), max(v)))
    return c

s = show('ours minus grandmaster at Sync arrival (t2 - t1)', load('sync.txt'))
q = show('ours minus grandmaster at Delay_Req departure (t3 - t4)', load('dreq.txt'))
if s and q:
    off, dly = [], []
    j = 0
    for x, y in q:
        while j + 1 < len(s) and s[j + 1][0] < x:
            j += 1
        if j + 1 < len(s) and s[j][0] <= x <= s[j + 1][0] and s[j + 1][0] - s[j][0] < 3 * 10**9:
            (x0, y0), (x1, y1) = s[j], s[j + 1]
            ys = y0 + (y1 - y0) * (x - x0) / (x1 - x0)
            off.append((ys + y) / 2)   # ((t2-t1) - (t4-t3)) / 2
            dly.append((ys - y) / 2)   # ((t2-t1) + (t4-t3)) / 2
    if off:
        mo, md = sum(off) / len(off), sum(dly) / len(dly)
        print('offset from the grandmaster: mean %+.1f ns, scatter %.1f ns RMS, %d samples'
              % (mo, rms([v - mo for v in off]), len(off)))
        print('path delay:                  mean %.1f ns, scatter %.1f ns RMS' % (md, rms([v - md for v in dly])))
