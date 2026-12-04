#!/usr/bin/env python3
# Collect the firmware's time stamp pages. usage: cptslog.py HOST SECONDS OUTDIR
# Writes each row once: sync.txt and dreq.txt ("n seq cpts_ticks gm_sec gm_ns
# corr_ns our_ntp_sec our_ntp_frac"), pps.txt ("n count cap det k cpts rem
# sync_n"), latch.txt and txstart.txt ("n ns"); and the counters pages at the
# start and the end (cpts, pru, gps, ntp, stats -first.txt and -last.txt).
import os, socket, sys, time

host, secs, out = sys.argv[1], float(sys.argv[2]), sys.argv[3]
os.makedirs(out, exist_ok=True)
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.settimeout(0.5)

def ask(letter):
    try:
        while True:  # drop late answers to earlier questions
            s.setblocking(False)
            s.recvfrom(2048)
    except (BlockingIOError, socket.timeout):
        pass
    s.settimeout(0.5)
    s.sendto(letter.encode(), (host, 9123))
    try:
        return s.recvfrom(2048)[0].decode(errors='replace')
    except socket.timeout:
        return None

COLS = {'m': 8, 'd': 8, 'p': 8, 'l': 2, 't': 2, 'e': 4, 'u': 3, 'b': 3}
NAME = {'m': 'sync', 'd': 'dreq', 'p': 'pps', 'l': 'latch', 't': 'txstart', 'e': 'events', 'u': 'txpairs', 'b': 'pred'}
PAGES = {'c': 'cpts', 'q': 'pru', 'g': 'gps', 'n': 'ntp', 's': 'stats', 'h': 'hold'}

def is_rows(text, k):
    try:
        return all(len([int(x) for x in l.split()]) == COLS[k] for l in text.splitlines())
    except ValueError:
        return False

seen = {k: -1 for k in COLS}
files = {k: open(os.path.join(out, NAME[k] + '.txt'), 'a') for k in COLS}
gaps = {k: 0 for k in COLS}
first = ask('c')
if first is None:
    sys.exit('no reply')
for k, name in PAGES.items():
    open(os.path.join(out, name + '-first.txt'), 'w').write(ask(k) or '')
end = time.time() + secs
lost = 0
while time.time() < end:
    for k in COLS:
        text = ask(k)
        if text is None:
            lost += 1
            continue
        if not is_rows(text, k):
            continue
        for line in text.splitlines():
            n = int(line.split()[0])
            if n <= seen[k]:
                continue
            if seen[k] >= 0 and n != seen[k] + 1:
                gaps[k] += n - seen[k] - 1
            seen[k] = n
            files[k].write(line + '\n')
        files[k].flush()
    time.sleep(1.0)
for k, name in PAGES.items():
    open(os.path.join(out, name + '-last.txt'), 'w').write(ask(k) or ask(k) or '')
print(', '.join('%s to n=%d (gaps %d)' % (NAME[k], seen[k], gaps[k]) for k in COLS)
      + ', unanswered polls %d' % lost)
