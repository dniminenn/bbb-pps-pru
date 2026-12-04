#!/usr/bin/env python3
# SPDX-License-Identifier: MIT-0
"""Writes the Grafana dashboard for the bare-metal clock.

usage: dashboard.py DATASOURCE_UID [CLOCK_HOST] > clock-chron.json
CLOCK_HOST is the value of the clock_host label the scrape job gives the
exporter's target.
"""
import json
import sys

DS = {"type": "prometheus", "uid": sys.argv[1]}
HOST = sys.argv[2] if len(sys.argv) > 2 else "chron"
SEL = '{clock_host="%s"}' % HOST
COLORS = ["#E8590C", "#1971C2", "#2F9E44", "#9C36B5", "#F08C00", "#868E96"]

panels = []
y = 0
x = 0
row_h = 0


def q(expr):
    return expr.replace("{}", SEL)


def targets(series):
    return [{"expr": q(e), "legendFormat": name, "refId": chr(65 + i), "editorMode": "code"}
            for i, (name, e) in enumerate(series)]


def place(p, w, h):
    global x, y, row_h
    if x + w > 24:
        x = 0
        y += row_h
        row_h = 0
    p["id"] = len(panels) + 1
    p["gridPos"] = {"h": h, "w": w, "x": x, "y": y}
    x += w
    row_h = max(row_h, h)
    panels.append(p)


def row(title):
    global x, y, row_h
    y += row_h
    x = 0
    row_h = 0
    panels.append({"type": "row", "title": title, "collapsed": False, "panels": [],
                   "gridPos": {"h": 1, "w": 24, "x": 0, "y": y}})
    y += 1


def stat(title, series, unit=None, steps=None, text="value_and_name", w=4):
    d = {"thresholds": {"mode": "absolute", "steps": steps or [{"color": "green", "value": None}]}}
    if unit:
        d["unit"] = unit
    place({"type": "stat", "title": title, "datasource": DS,
           "fieldConfig": {"defaults": d, "overrides": []},
           "options": {"reduceOptions": {"calcs": ["lastNotNull"], "fields": "", "values": False},
                       "colorMode": "value", "graphMode": "none", "textMode": text, "justifyMode": "auto"},
           "targets": targets(series)}, w, 4)


def graph(title, series, unit=None, w=12):
    d = {"custom": {"lineWidth": 1, "fillOpacity": 6, "showPoints": "never", "spanNulls": 120000}}
    if unit:
        d["unit"] = unit
    over = [{"matcher": {"id": "byName", "options": name},
             "properties": [{"id": "color", "value": {"mode": "fixed", "fixedColor": COLORS[i % len(COLORS)]}}]}
            for i, (name, _) in enumerate(series)]
    place({"type": "timeseries", "title": title, "datasource": DS,
           "fieldConfig": {"defaults": d, "overrides": over},
           "options": {"legend": {"displayMode": "list", "placement": "bottom", "showLegend": True},
                       "tooltip": {"mode": "multi", "sort": "desc"}},
           "targets": targets(series)}, w, 8)


def rate(key):
    return "rate(bbbclock_%s{}[5m])" % key


def hourly(key):
    return "increase(bbbclock_%s{}[1h])" % key


GOOD_1 = [{"color": "red", "value": None}, {"color": "green", "value": 1}]
BAD_1 = [{"color": "green", "value": None}, {"color": "orange", "value": 1}]

row("Clock")
stat("Firmware answers", [("up", "bbbclock_up{}")], steps=GOOD_1)
stat("Stratum", [("stratum", "ntp_stratum{}")], steps=[{"color": "green", "value": None}, {"color": "red", "value": 2}])
stat("GPS lock", [("lock", "ntp_gps_lock{}")], steps=GOOD_1)
stat("Holdover", [("holdover", "ntp_gps_holdover{}")], steps=BAD_1)
stat("Root dispersion", [("dispersion", "ntp_root_dispersion_seconds{}")], unit="s")
stat("Uptime", [("uptime", "ntp_uptime_seconds{}")], unit="s")
graph("GPS pulse against the fitted clock", [("last pulse", "ntp_clock_offset_seconds{}"), ("rms", "ntp_rms_offset_seconds{}")], unit="s")
graph("Oscillator against GPS", [("frequency", "ntp_frequency_ppm{}")], unit="ppm")

row("Seen from outside · ntpqual")
graph("Offset, delay-gated mean (1m window)",
      [("{{observer}}", 'ntpqual_offset_gated_mean_seconds{target="%s",mode="interleaved",window="1m"}' % HOST)], unit="s")
graph("Path delay p50 (1m window)",
      [("{{observer}}", 'ntpqual_delay_p50_seconds{target="%s",mode="interleaved",window="1m"}' % HOST)], unit="s")

row("GPS receiver")
graph("Satellites and fix", [("satellites used", "gps_satellites_used{}"), ("fix type", "gps_fix_type{}")], w=8)
graph("Pulses", [("accepted /s", rate("clk_pulses")), ("rejected /h", hourly("clk_rejects")),
                 ("without a time /h", hourly("pps_unlabelled")), ("wrong second /h", hourly("clk_mislabels"))], w=8)
graph("Serial link", [("bytes /s", rate("gps_bytes")), ("errors /h", hourly("gps_errors")),
                      ("overruns /h", hourly("gps_overruns")), ("speed changes /h", hourly("gps_baud_changes"))], w=8)

row("Serving")
graph("NTP requests /s", [("all", rate("ntp_requests")), ("basic", rate("ntp_basic")),
                          ("interleaved", rate("ntp_interleaved")), ("refused, no time", rate("ntp_unlocked"))], w=8)
graph("Basic replies on the transmit grid", [("on their slot /s", rate("txg_on_slot")), ("off their slot /h", hourly("txg_off_slot")),
                                             ("sent without a primer /h", hourly("ntp_unprimed"))], w=8)
graph("Timed sends", [("timed /s", rate("tx_timed")), ("late /h", hourly("tx_late")),
                      ("untimed /h", hourly("tx_untimed")), ("unstamped /h", hourly("tx_unstamped"))], w=8)
graph("PTP grandmaster", [("Sync /s", rate("ptp_sync")), ("Announce /s", rate("ptp_announce")),
                          ("Delay_Resp /s", rate("ptp_delay_resp")), ("domain", "bbbclock_ptp_domain{}")], w=8)
graph("Time stamp unit", [("events /s", rate("events")), ("transmit stamps missed /h", hourly("tx_missed")),
                          ("receive stamps missed /h", hourly("rxq_missed")), ("queue resynced /h", hourly("rxq_resynced")),
                          ("FIFO full /h", hourly("full_drains"))], w=8)
graph("PRUs", [("bridge failures /h", hourly("bridge_fail")), ("fires missed /h", hourly("fire_missed")),
               ("fires timed out /h", hourly("fire_timeout")), ("32 kHz snapshots missed /h", hourly("tcxo_missed_snaps"))], w=8)

row("DS3231 holdover")
stat("TCXO reference", [("valid", "ntp_tcxo_valid{}")], steps=GOOD_1)
stat("TCXO against GPS", [("error", "ntp_tcxo_err_ppm{}")], unit="ppm")
stat("Model residual", [("residual", "ntp_tcxo_residual_ppm{}")], unit="ppm")
stat("Die temperature", [("temperature", "ntp_rtc_temp_celsius{}")], unit="celsius")
stat("Samples learned", [("samples", "ntp_tcxo_samples{}")])
stat("Table saves", [("saves", "bbbclock_store_seq{}")])
graph("TCXO error and die temperature", [("error ppm", "ntp_tcxo_err_ppm{}"), ("temperature C", "ntp_rtc_temp_celsius{}")])
graph("Model residual", [("residual", "ntp_tcxo_residual_ppm{}"), ("tracking", "bbbclock_tcxo_track_err_ppt{} / 1e6"),
                         ("step", "bbbclock_tcxo_step_err_ppt{} / 1e6")], unit="ppm")
graph("Root dispersion and time without GPS", [("dispersion", "ntp_root_dispersion_seconds{}"), ("without GPS", "bbbclock_coast_s{}")], unit="s")
graph("RTC and table store", [("RTC bus errors /h", hourly("rtc_errors")), ("store errors /h", hourly("store_errors")),
                              ("32 kHz slips /h", hourly("tcxo_slips")), ("RTC offset s", "ntp_rtc_offset_seconds{}")])

row("Network and board")
graph("Frames /s", [("received", rate("rx_frames")), ("for this address", rate("rx_ours")), ("sent", rate("tx_frames"))], w=8)
graph("Errors /h", [("receive", hourly("rx_err")), ("transmit", hourly("tx_err")), ("CRC", hourly("hw_rx_crc")),
                    ("DMA overrun", hourly("hw_rx_dma_overrun")), ("link changes", hourly("link_changes"))], w=8)
stat("Last reset", [("{{reset_reason}} · before it {{prev_status}} {{prev_detail}} · {{version}}", "bbbclock_info{}")], text="name", w=8)

print(json.dumps({
    "uid": "clock-" + HOST, "title": HOST + " · bare metal", "tags": ["clocks"], "timezone": "browser",
    "schemaVersion": 39, "version": 1, "editable": True, "refresh": "30s", "time": {"from": "now-6h", "to": "now"},
    "links": [{"type": "dashboards", "tags": ["clocks"], "asDropdown": True, "title": "Clocks", "includeVars": False,
               "keepTime": True, "icon": "external link", "targetBlank": False, "url": ""}],
    "panels": panels}, indent=1))
