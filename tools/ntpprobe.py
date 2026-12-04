#!/usr/bin/env python3
# Ask an NTP server the time, against this host's clock.
# usage: ntpprobe.py HOST [COUNT [INTERVAL_S]]
# Prints per query: leap, stratum, refid, offset and delay in microseconds.
# Software time stamps: good to tens of microseconds, enough to check the
# second and the sign, not the nanoseconds.
import socket, struct, sys, time

host = sys.argv[1]
count = int(sys.argv[2]) if len(sys.argv) > 2 else 5
gap = float(sys.argv[3]) if len(sys.argv) > 3 else 1.0
EPOCH = 2208988800

def to_ntp(t):
    s = int(t)
    return s + EPOCH, int((t - s) * (1 << 32))

def from_ntp(s, f):
    return (s - EPOCH) + f / (1 << 32)

sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
sock.settimeout(1.0)
offs = []
for i in range(count):
    t1 = time.time()
    s, f = to_ntp(t1)
    sock.sendto(struct.pack('!B39xII', 0x23, s, f), (host, 123))
    try:
        data, _ = sock.recvfrom(128)
    except socket.timeout:
        print('%d no reply' % i)
        time.sleep(gap)
        continue
    t4 = time.time()
    if len(data) < 48:
        print('%d short reply' % i)
        continue
    b0, stratum, poll, prec = struct.unpack('!BBbb', data[:4])
    refid = data[12:16]
    o_s, o_f, r_s, r_f, x_s, x_f = struct.unpack('!6I', data[24:48])
    if (o_s, o_f) != (s, f):
        print('%d origin does not match the request' % i)
    t2, t3 = from_ntp(r_s, r_f), from_ntp(x_s, x_f)
    off = ((t2 - t1) + (t3 - t4)) / 2
    delay = (t4 - t1) - (t3 - t2)
    offs.append(off)
    print('%d leap %d stratum %d refid %r precision %d offset_us %+.1f delay_us %.1f server_turnaround_us %.1f'
          % (i, b0 >> 6, stratum, refid.rstrip(b'\0').decode(errors='replace'), prec,
             off * 1e6, delay * 1e6, (t3 - t2) * 1e6))
    time.sleep(gap)
if offs:
    offs.sort()
    print('median offset_us %+.1f over %d replies' % (offs[len(offs) // 2] * 1e6, len(offs)))
