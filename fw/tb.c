// SPDX-License-Identifier: MIT-0
#include "tb.h"
#include "clock.h"
#include "config.h"
#include "ds3231.h"
#include "estore.h"
#include "hw.h"
#include "lib.h"
#include "nmea.h"
#include "pru.h"
#include "prut.h"
#include "tcxo.h"
#include "ubx.h"
#include "uart.h"

static int uart_err = -100;
static uint32_t gps_sec, bytes, labels_ubx, labels_nmea, unlabelled, pulses;
static int gps_fresh;
/* message starts seen; none for a while means the receiver talks at its other speed */
static uint32_t gps_baud = CFG_GPS_BAUD, starts, starts_seen, quiet_s, baud_changes;
static uint8_t prev_c;
static uint32_t labels_seen, unlabelled_s, pvt_asked;
/* the receiver's word on the edge of the pulse to come */
static uint32_t tp_seen, tp_n_seen, tp_quiet_s, tp_asked, tp_used, tp_unpaired, label_itow;
static int32_t tp_last_ps;
static int rtc_err = -100;
static int holdover;             /* serving without GPS */
static uint32_t pps_ignore_s;    /* test: pretend the pulses stopped */
static int64_t disp_ns = 1000000000; /* how wrong the served time may be */
static int64_t grow_ps, grown_s; /* holdover: error allowed for so far, and up to which second */
static uint32_t mid_sec, t_mid;
static int mid_due;

void tb_init(void) {
  clk_init();
  tcxo_init();
  uart_err = uart_init(CFG_GPS_BAUD);
  rtc_err = rtc_init();
  if (!rtc_err) store_init();
}

void tb_poll(void) {
  if (uart_err) return;
  uint8_t c;
  /* bounded: the FIFO holds 64 */
  for (int i = 0; i < 96 && uart_rx(&c); i++) {
    bytes++;
    if ((prev_c == '$' && c == 'G') || (prev_c == 0xB5 && c == 0x62)) starts++;
    prev_c = c;
    uint32_t s;
    if (ubx_feed(c, &s)) { gps_sec = s; gps_fresh = 1; labels_ubx++; label_itow = ubx_itow_ms; }
    if (nmea_feed((char)c, &s)) { gps_sec = s; gps_fresh = 1; labels_nmea++; }
  }
  if (mid_due && (int32_t)(ticks() - t_mid) >= 0) { mid_due = 0; rtc_mid(mid_sec); }
  rtc_step();
  store_step();
}

/* The edge message names its pulse by time of week: it must be the one a
 * second after the solution that labels this pulse, or it is not used. */
static int32_t edge_q16(int have) {
  int fresh = ubx_tp_n != tp_seen;
  tp_seen = ubx_tp_n;
  if (!fresh || !have) return 0;
  int32_t d = (int32_t)(ubx_tp_tow_ms - label_itow - 1000);
  if (d < -302400000) d += 604800000;
  if (d > 302400000) d -= 604800000;
  int32_t q = ubx_tp_qerr_ps;
  /* a UTC time of week is whole leap seconds from the GPS one */
  int paired = ubx_tp_flags & 1 ? d % 1000 == 0 && d > -60000 && d < 60000 : d == 0;
  if (!paired || ubx_tp_flags & 0x10 || q > GPS_EDGE_MAX_PS || q < -GPS_EDGE_MAX_PS) { tp_unpaired++; return 0; }
  tp_used++;
  tp_last_ps = q;
  return (int32_t)((int64_t)q * 65536 / (int64_t)(1000000000000ull / TICK_HZ));
}

void tb_pps(uint32_t cap, int in_step) {
  pulses++;
  int have = gps_fresh && in_step;
  if (!have) unlabelled++;
  uint32_t before = clk_get_stats()->pulses;
  int32_t edge = edge_q16(have);
  /* the sentence before a pulse names the second that pulse ends */
  if (!pps_ignore_s) clk_pulse(cap, edge, have, gps_sec + 1);
  gps_fresh = 0;
  if (clk_get_stats()->pulses != before && clk_fit_full()) {
    /* the RTC is set and checked against whole seconds of GPS time */
    mid_sec = clk_last_sec();
    rtc_pps(mid_sec);
    t_mid = ticks() + tick_hz / 2;
    mid_due = 1;
  }
}

/* Holdover rules, as the ESP32 firmware has them: with a learned TCXO up to
 * 72 h, on the bare crystal one hour, and never past 10 ms of predicted error. */
void tb_second(void) {
  const struct rtc_stats* r = rtc_get_stats();
  const struct tcxo_stats* t = tcxo_get_stats();
  if (pps_ignore_s) pps_ignore_s--;
  if (starts != starts_seen) {
    starts_seen = starts;
    quiet_s = 0;
  } else if (++quiet_s >= GPS_QUIET_S) {
    quiet_s = 0;
    gps_baud = gps_baud == CFG_GPS_BAUD ? GPS_BAUD_COLD : CFG_GPS_BAUD;
    uart_err = uart_init(gps_baud);
    baud_changes++;
  }
  /* messages but not this one: a receiver on its own settings does not send it */
  if (labels_ubx != labels_seen) {
    labels_seen = labels_ubx;
    unlabelled_s = 0;
  } else if (!quiet_s && ++unlabelled_s >= GPS_UNLABELLED_S) {
    unlabelled_s = 0;
    uart_tx(ubx_want_pvt, UBX_WANT_PVT_LEN);
    pvt_asked++;
  }
  /* the same for the edge message, which a receiver may not have at all */
  if (ubx_tp_n != tp_n_seen) {
    tp_n_seen = ubx_tp_n;
    tp_quiet_s = 0;
  } else if (labels_ubx && ++tp_quiet_s >= GPS_EDGE_ASK_S) {
    tp_quiet_s = 0;
    uart_tx(ubx_want_tp, UBX_WANT_TP_LEN);
    tp_asked++;
  }
  rtc_second();
  store_second();
  tcxo_second(clk_fit_full() && !clk_coasting() ? clk_fit_rate_q16() : 0, r->temp_fresh, r->temp_q4);
  int64_t hold = tcxo_hold_rate_q16();
  clk_second(pru_tsctr(), hold);
  if (!clk_valid()) { holdover = 0; disp_ns = 1000000000; return; }
  int64_t since = clk_coast_s();
  /* the fit's residual in ns (5 ns a tick, Q8) and a floor */
  int64_t base = (int64_t)clk_get_stats()->resid_rms_q8 * 5 / 256 + TB_DISP_FLOOR_NS;
  if (since < 3) {
    holdover = 0;
    disp_ns = base;
    grow_ps = grown_s = 0;
    return;
  }
  holdover = 1;
  /* each second adds what the rate could have been wrong by during it */
  int64_t limit, was = grown_s;
  grown_s = since;
  if (hold) {
    int64_t floor_ppt = t->from == TCXO_FROM_FREE ? 500000 : 150000;
    grow_ps += (t->resid_ppt > floor_ppt ? t->resid_ppt : floor_ppt) * (since - was);
    limit = 72 * 3600;
  } else {
    /* 0.5 ppm per hour of drift, the fit lagging it by half its window */
    grow_ps += 139 * (FIT_N / 2) * (since - was) + 69 * (since * since - was * was);
    limit = 3600;
  }
  disp_ns = base + grow_ps / 1000;
  if (since > limit || disp_ns > 10000000) clk_unlock();
}

int tb_locked(void) { return clk_valid(); }
int tb_holdover(void) { return holdover; }
int64_t tb_disp_ns(void) { return disp_ns; }
int64_t tb_grow_ns(void) { return grow_ps / 1000; }
void tb_ignore_pps(uint32_t s) { pps_ignore_s = s; }

int tb_ntp_tsctr(uint32_t t, int32_t extra_q16, uint32_t* sec, uint32_t* frac) {
  return clk_ntp(t, extra_q16, sec, frac);
}

int tb_ntp_cpts(uint32_t c, int32_t shift_ns, uint32_t* sec, uint32_t* frac) {
  uint32_t k, rem;
  if (!prut_k(&k)) return 0;
  uint32_t t = pru_cpts_to_tsctr(c, k, pru_tsctr(), &rem);
  /* 65536 / 5 ticks per ns */
  return clk_ntp(t, ((int32_t)rem + shift_ns) * NS_Q16, sec, frac);
}

int tb_text(char* buf, int max) {
  const struct clk_stats* c = clk_get_stats();
  struct ob o = {buf, buf + max};
  ob_kv(&o, "uart_init", uart_err);
  ob_kv(&o, "gps_bytes", bytes);
  ob_kv(&o, "gps_baud", gps_baud);
  ob_kv(&o, "gps_baud_changes", baud_changes);
  ob_kv(&o, "gps_pvt_asked", pvt_asked);
  ob_kv(&o, "gps_fix", ubx_fix);
  ob_kv(&o, "gps_sats", ubx_sats);
  ob_kv(&o, "gps_overruns", uart_overruns);
  ob_kv(&o, "gps_errors", uart_errors);
  ob_kv(&o, "labels_ubx", labels_ubx);
  ob_kv(&o, "labels_nmea", labels_nmea);
  ob_kv(&o, "gps_ntp_sec", gps_sec);
  ob_kv(&o, "edge_msgs", ubx_tp_n);
  ob_kv(&o, "edge_asked", tp_asked);
  ob_kv(&o, "edge_used", tp_used);
  ob_kv(&o, "edge_unpaired", tp_unpaired);
  ob_kv(&o, "edge_ps", tp_last_ps);
  ob_kv(&o, "edge_flags", ubx_tp_flags);
  ob_kv(&o, "pps_seen", pulses);
  ob_kv(&o, "pps_unlabelled", unlabelled);
  ob_kv(&o, "clk_valid", clk_valid());
  ob_kv(&o, "clk_coasting", clk_coasting());
  ob_kv(&o, "clk_coast_s", clk_coast_s());
  ob_kv(&o, "clk_pulses", c->pulses);
  ob_kv(&o, "clk_rejects", c->rejects);
  ob_kv(&o, "clk_mislabels", c->mislabels);
  ob_kv(&o, "clk_resets", c->resets);
  ob_kv(&o, "clk_fit_points", c->count);
  ob_kv(&o, "clk_rate_q16", c->rate_q16);
  ob_kv(&o, "clk_resid_rms_q8", c->resid_rms_q8);
  ob_kv(&o, "clk_last_resid_q8", c->last_resid_q8);
  ob_kv(&o, "clk_drift_q16", c->drift_q16);
  ob_kv(&o, "clk_last_sec", clk_last_sec());
  return (int)(o.p - buf);
}

int tb_hold_text(char* buf, int max) {
  const struct tcxo_stats* t = tcxo_get_stats();
  const struct tcxo_table* tb = tcxo_get_table();
  const struct rtc_stats* r = rtc_get_stats();
  struct ob o = {buf, buf + max};
  ob_kv(&o, "locked", clk_valid());
  ob_kv(&o, "holdover", holdover);
  ob_kv(&o, "coast_s", clk_coast_s());
  ob_kv(&o, "disp_ns", disp_ns);
  ob_kv(&o, "pps_ignore_s", pps_ignore_s);
  ob_kv(&o, "tcxo_valid", t->ratio_valid);
  ob_kv(&o, "tcxo_hold_ok", t->hold_ok);
  ob_kv(&o, "tcxo_from", t->from);
  ob_kv(&o, "tcxo_hi_ppt", t->hi_ppt);
  ob_kv(&o, "tcxo_hi_n", t->hi_n);
  ob_kv(&o, "tcxo_lo_ppt", t->lo_ppt);
  ob_kv(&o, "tcxo_lo_n", t->lo_n);
  ob_kv(&o, "tcxo_k_ppm", t->k_ppm);
  ob_kv(&o, "tcxo_step_err_ppt", t->step_err_ppt);
  ob_kv(&o, "tcxo_track_err_ppt", t->track_err_ppt);
  ob_kv(&o, "tcxo_xtal_ppt", t->xtal_ppt);
  ob_kv(&o, "tcxo_err_ppt", t->err_ppt);
  ob_kv(&o, "tcxo_resid_ppt", t->resid_ppt);
  ob_kv(&o, "tcxo_samples", tb->global_n);
  ob_kv(&o, "tcxo_global_ppt", tb->global_ppt);
  ob_kv(&o, "tcxo_slips", t->slips);
  ob_kv(&o, "tcxo_bad_spacing", t->bad_spacing);
  ob_kv(&o, "tcxo_bad_off", t->bad_off);
  ob_kv(&o, "tcxo_bad_n", t->bad_n);
  ob_kv(&o, "rtc_init", rtc_err);
  ob_kv(&o, "rtc_present", r->present);
  ob_kv(&o, "rtc_temp_fresh", r->temp_fresh);
  ob_kv(&o, "rtc_temp_mc", (int64_t)r->temp_q4 * 250);
  ob_kv(&o, "rtc_offset_s", r->offset_s);
  ob_kv(&o, "rtc_writes", r->writes);
  ob_kv(&o, "rtc_errors", r->errors);
  const struct store_stats* ss = store_get_stats();
  ob_kv(&o, "store_ready", ss->ready);
  ob_kv(&o, "store_loaded", ss->loaded);
  ob_kv(&o, "store_busy", ss->busy);
  ob_kv(&o, "store_seq", ss->seq);
  ob_kv(&o, "store_saves", ss->saves);
  ob_kv(&o, "store_errors", ss->errors);
  ob_kv(&o, "store_bytes", ss->bytes);
  return (int)(o.p - buf);
}
