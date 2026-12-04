#!/usr/bin/env python3
# SPDX-License-Identifier: MIT-0
"""Prometheus exporter for the bare-metal clock.

The clock has no HTTP server. On each scrape this asks it for its statistics
pages over UDP and serves them as metrics: every numeric key as
bbbclock_<key>, and the ones other clocks' dashboards already use under the
names they use there.
"""
import argparse
import socket
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

# statistics, time stamp unit, GPS and clock, holdover, NTP and PTP, PRUs
PAGES = (b"s", b"c", b"g", b"h", b"n", b"q")

# shared name: (statistics key, scale)
COMPAT = {
    "ntp_uptime_seconds": ("up_s", 1),
    "ntp_frequency_ppm": ("clk_rate_q16", 1 / 65536 / 200),
    "ntp_gps_lock": ("locked", 1),
    "ntp_gps_fit_valid": ("clk_valid", 1),
    "ntp_gps_holdover": ("holdover", 1),
    "ntp_requests_total": ("ntp_requests", 1),
    "ntp_interleaved_served_total": ("ntp_interleaved", 1),
    "ntp_pps_count": ("pps_seen", 1),
    "ntp_pps_rejects_total": ("clk_rejects", 1),
    "ntp_nmea_mispair_total": ("clk_mislabels", 1),
    "ntp_clock_offset_seconds": ("clk_last_resid_q8", 5e-9 / 256),
    "ntp_rms_offset_seconds": ("clk_resid_rms_q8", 5e-9 / 256),
    "ntp_pps_jitter_seconds": ("clk_resid_rms_q8", 5e-9 / 256),
    "ntp_root_dispersion_seconds": ("disp_ns", 1e-9),
    "ntp_tcxo_valid": ("tcxo_valid", 1),
    "ntp_tcxo_err_ppm": ("tcxo_err_ppt", 1e-6),
    "ntp_tcxo_residual_ppm": ("tcxo_resid_ppt", 1e-6),
    "ntp_tcxo_samples": ("tcxo_samples", 1),
    "ntp_rtc_present": ("rtc_present", 1),
    "ntp_rtc_offset_seconds": ("rtc_offset_s", 1),
    "ntp_rtc_temp_celsius": ("rtc_temp_mc", 1e-3),
    "gps_satellites_used": ("gps_sats", 1),
    "gps_fix_type": ("gps_fix", 1),
}

# text keys, served as labels of bbbclock_info
INFO = ("version", "reset_reason", "prev_status", "prev_detail")


def query(addr, timeout):
    """Returns the clock's statistics as a dict, empty if it does not answer."""
    out = {}
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.settimeout(timeout)
        for page in PAGES:
            try:
                s.sendto(page, addr)
                text = s.recv(2048).decode("ascii", "replace")
            except OSError:
                if not out:
                    break
                continue
            for line in text.splitlines():
                key, _, val = line.partition(" ")
                if key and val:
                    out[key] = val
    return out


def render(stats):
    lines = ["bbbclock_up %d" % (1 if stats else 0)]
    if not stats:
        return "\n".join(lines) + "\n"
    info = ['%s="%s"' % (k, stats[k].replace('"', "")) for k in INFO if k in stats]
    if info:
        lines.append("bbbclock_info{%s} 1" % ",".join(info))
    num = {}
    for key, val in stats.items():
        parts = val.split()
        if len(parts) != 1:
            continue
        try:
            num[key] = float(parts[0])
        except ValueError:
            continue
        lines.append("bbbclock_%s %s" % (key, parts[0]))
    for name, (key, scale) in COMPAT.items():
        if key in num:
            lines.append("%s %.12g" % (name, num[key] * scale))
    if "locked" in num:
        lines.append("ntp_stratum %d" % (1 if num["locked"] else 16))
    return "\n".join(lines) + "\n"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--clock", default="192.168.1.123:9123")
    ap.add_argument("--listen", default="127.0.0.1:9207")
    ap.add_argument("--timeout", type=float, default=1.0)
    a = ap.parse_args()
    host, port = a.clock.rsplit(":", 1)
    clock = (host, int(port))

    class Handler(BaseHTTPRequestHandler):
        def do_GET(self):
            body = render(query(clock, a.timeout)).encode()
            self.send_response(200)
            self.send_header("Content-Type", "text/plain; version=0.0.4")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def log_message(self, *args):
            pass

    lhost, lport = a.listen.rsplit(":", 1)
    ThreadingHTTPServer((lhost, int(lport)), Handler).serve_forever()


if __name__ == "__main__":
    main()
