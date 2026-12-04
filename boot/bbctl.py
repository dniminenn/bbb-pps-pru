#!/usr/bin/env python3
# Board side of the bareboot trials. Run as root from /dev/shm.
# Touches a module only after its CM CLKCTRL reads MODULEMODE=2, IDLEST=0: an unclocked access external-aborts.
import mmap, os, struct, sys, time

ARM = 0x5AFEB007
CM_RTC_CLKCTRL, CM_RTC_CLKSTCTRL = 0x44E00800, 0x44E00804
CM_WDT1_CLKCTRL = 0x44E004D4
PM_CONTROL = '/sys/bus/platform/devices/44e3e074.target-module/power/control'
PRM_RSTST = 0x44E00F08
RTC = 0x44E3E000
S0, S1, S2, KICK0, KICK1 = RTC + 0x60, RTC + 0x64, RTC + 0x68, RTC + 0x6C, RTC + 0x70

fd = os.open('/dev/mem', os.O_RDWR | os.O_SYNC)
maps = {}

def _m(a):
    pg = a & ~0xfff
    if pg not in maps:
        maps[pg] = mmap.mmap(fd, 0x1000, mmap.MAP_SHARED, mmap.PROT_READ | mmap.PROT_WRITE, offset=pg)
    return maps[pg], a - pg

def rd(a):
    m, o = _m(a)
    return struct.unpack('<I', m[o:o + 4])[0]

def wr(a, v):
    m, o = _m(a)
    m[o:o + 4] = struct.pack('<I', v & 0xffffffff)

def wait(pred, ms=200):
    end = time.monotonic() + ms / 1000
    while time.monotonic() < end:
        if pred():
            return True
    return pred()

def functional(clkctrl):
    return (rd(clkctrl) & 0x30003) == 2

class RtcClock:
    """Hold the RTC target-module runtime-resumed through ti-sysc; direct CM writes leave IDLEST at 3."""
    def __enter__(self):
        self.prev = open(PM_CONTROL).read().strip()
        if self.prev != 'on':
            open(PM_CONTROL, 'w').write('on')
        if not wait(lambda: functional(CM_RTC_CLKCTRL), 500):
            self.restore()
            raise SystemExit('RTC module did not become functional; not touching it')
        return self

    def restore(self):
        if self.prev != 'on':
            open(PM_CONTROL, 'w').write(self.prev)

    def __exit__(self, *a):
        self.restore()

def rtc_write(addr, v):
    wr(KICK0, 0x83E70B13)
    wr(KICK1, 0x95A4F1E0)
    wr(addr, v)
    ok = rd(addr) == (v & 0xffffffff)
    wr(KICK0, 0)
    return ok

def bswap(v):
    return struct.unpack('<I', struct.pack('>I', v))[0]

def decode(s0, s1, s2):
    out = []
    if s0 == ARM:
        out.append('s0: ARMED (hook will fire on next boot)')
    elif s0 >> 16 == 0x0B5E:
        out.append('s0: hook consumed arm, step %d (1=consumed, 2=go issued, image never recorded)' % (s0 & 0xffff))
    elif s0 >> 24 == 0xBA:
        st = {1: 'entered', 2: 'probed', 3: 'reset requested', 4: 'hanging on U-Boot WDT',
              5: 'hanging on own WDT', 6: 'hanging, NO WDT'}.get((s0 >> 20) & 0xf, '?')
        exc = {0: 'none', 1: 'undef', 2: 'svc', 3: 'pabt', 4: 'dabt', 5: 'unused', 6: 'irq', 7: 'fiq'}[(s0 >> 16) & 0xf]
        ub = (s0 >> 8) & 0xff
        ubs = 'not scanned' if ub == 0 else 'not found' if ub == 0xff else 'U-Boot 20%x' % ub
        out.append('s0: image stage=%s exception=%s uboot=%s rstst_at_entry=0x%02x' % (st, exc, ubs, s0 & 0xff))
        if s1 >> 31:
            wclr, wldr = (s1 >> 24) & 0x3f, (s1 & 0xffff) << 16
            div = (1 << ((wclr >> 2) & 7)) if wclr & 0x20 else 1
            out.append('s1: WDT1 clocked counting=%d WCLR=0x%02x WSPR=0x..%02x WLDR=0x%08x timeout=%.1fs'
                       % ((s1 >> 30) & 1, wclr, (s1 >> 16) & 0xff, wldr, ((1 << 32) - wldr) * div / 32768))
        else:
            out.append('s1: WDT1 not clocked when the image ran (raw 0x%08x)' % s1)
    b = bswap(s2)
    if b >> 16 == 0xB001:
        out.append('s2: U-Boot bootcount=%d' % (b & 0xffff))
    return out

def status():
    print('prm_rstst        0x%08x' % rd(PRM_RSTST))
    print('cm_rtc_clkctrl   0x%08x  clkstctrl 0x%08x' % (rd(CM_RTC_CLKCTRL), rd(CM_RTC_CLKSTCTRL)))
    print('cm_wdt1_clkctrl  0x%08x' % rd(CM_WDT1_CLKCTRL))
    with RtcClock():
        s = [rd(S0), rd(S1), rd(S2)]
    print('rtc_scratch      0x%08x 0x%08x 0x%08x' % tuple(s))
    for line in decode(*s):
        print('  ' + line)
    return s

def main():
    cmd = sys.argv[1] if len(sys.argv) > 1 else 'status'
    if cmd == 'status':
        status()
    elif cmd == 'arm':
        with RtcClock():
            ok = rtc_write(S0, ARM)
        print('armed' if ok else 'ARM WRITE DID NOT READ BACK')
        sys.exit(0 if ok else 1)
    elif cmd == 'disarm':
        with RtcClock():
            ok = rtc_write(S0, 0)
        print('disarmed' if ok else 'DISARM DID NOT READ BACK')
        sys.exit(0 if ok else 1)
    elif cmd == 'mark':
        v0, v1 = int(sys.argv[2], 16), int(sys.argv[3], 16)
        if v0 == ARM:
            sys.exit('refusing to write the arm value as a mark')
        with RtcClock():
            ok = rtc_write(S0, v0) and rtc_write(S1, v1)
        print('marked' if ok else 'MARK DID NOT READ BACK')
        sys.exit(0 if ok else 1)
    else:
        sys.exit('usage: bbctl.py status|arm|disarm|mark S0HEX S1HEX')

main()
