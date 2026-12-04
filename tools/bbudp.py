#!/usr/bin/env python3
# Talk to the firmware's UDP statistics port.
# usage: bbudp.py HOST stats|reset|wdtstop|denied|burst [timeout_s]
#        bbudp.py HOST hold SECONDS   act as if GPS pulses stop for that long
#        bbudp.py HOST store          save the learned TCXO table now
#        bbudp.py HOST linux          warm reset into Linux
#        bbudp.py HOST cal RX_NS TX_NS  set the calibration until the next reset
import os, re, socket, sys, time

host, what = sys.argv[1], sys.argv[2]
tmo = float(sys.argv[3]) if len(sys.argv) > 3 and what not in ('hold', 'cal') else 1.0
here = os.path.dirname(os.path.abspath(__file__))
if what in ('reset', 'wdtstop', 'hold', 'store', 'linux', 'cal'):
    tok = re.search(r'#define\s+CFG_CMD_TOKEN\s+"([^"]*)"', open(os.path.join(here, '..', 'fw', 'config.local.h')).read()).group(1)
    msg = {'reset': 'R ', 'store': 'S ', 'linux': 'L '}.get(what, 'W ') + tok + '\n'
    if what == 'hold':
        msg = 'H ' + tok + ' %d\n' % int(sys.argv[3])
    if what == 'cal':
        msg = 'C ' + tok + ' %d %d\n' % (int(sys.argv[3]), int(sys.argv[4]))
elif what == 'denied':
    msg = 'R wrong-token\n'
else:
    msg = '\n'
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.settimeout(tmo)
if what == 'burst':
    s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4 << 20)
    def phase(n, gap):
        got = 0
        t0 = time.time()
        for i in range(n):
            s.sendto(b'\n', (host, 9123))
            if gap:
                time.sleep(gap)
        s.settimeout(2.0)
        while True:
            try:
                s.recvfrom(2048)
                got += 1
            except socket.timeout:
                break
        print('burst %d sent gap_ms %g answered %d lost %d send_s %.3f' % (n, gap * 1000, got, n - got, time.time() - t0 - 2.0))
        return got == n
    ok = phase(200, 0.005)
    ok = phase(50, 0) and ok
    sys.exit(0 if ok else 1)
t0 = time.time()
s.sendto(msg.encode(), (host, 9123))
try:
    data, _ = s.recvfrom(2048)
except socket.timeout:
    sys.exit('no reply')
sys.stdout.write('%% sent %.3f rtt_ms %.2f\n' % (t0, (time.time() - t0) * 1000))
sys.stdout.write(data.decode(errors='replace'))
