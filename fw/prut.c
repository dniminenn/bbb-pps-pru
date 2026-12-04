// SPDX-License-Identifier: MIT-0
#include "prut.h"
#include "config.h"
#include "cpsw.h"
#include "cpts.h"
#include "hw.h"
#include "lib.h"
#include "meas.h"
#include "pru.h"
#include "tb.h"
#include "tcxo.h"

#define PPS_LOG 16
#define BRIDGES_PER_S 16
#define FIRES_PER_S 6
#define RAW 96 /* samples a page holds */
#define FIRE_LEAD 4000u /* ticks ahead of the ARM's reading: 20 us */
#define HIST 24

enum { FIRE_LOCAL, FIRE_OCP_RAM, FIRE_CPTS, FIRE_MODES };
/* PRU1's own data RAM as it addresses it, and descriptor memory nothing uses */
#define FIRE_ADDR_LOCAL 0x00000400u
#define FIRE_ADDR_OCP_RAM (CPPI_RAM + 0x1F00u)
#define FIRE_ADDR_TS_PUSH (CPSW_CPTS + 0x0Cu)

struct hist {
  uint32_t n, under, over, bin[HIST];
  int32_t min, max, base;
};

static int init_err = -1000;
static struct { uint32_t n; struct { uint32_t count, cap, det, k, cpts, rem, sync_n; } e[PPS_LOG]; } ppslog;
static uint32_t c_ref;
static uint32_t pps_last_count, pps_last_cap, pps_delta, pps_seen;
static uint32_t tc_last_edges, tc_last_tsctr, tc_delta, tc_min = ~0u, tc_max, tc_snaps, tc_tmo, tc_glitch;
static uint32_t tc_bad_step;
static struct pru_kfilt kf;
static uint32_t k_epochs;
static uint32_t k_now, k_first, k_wmin, k_used, k_sets, br_ok, br_fail, br_nopush, br_rej;
static int32_t k_dmin, k_dmax;
static int have_k;
static uint32_t br_w_min = ~0u, br_w_max, br_w12_min = ~0u, br_w12_max;
struct raw { uint32_t n; int32_t v[RAW]; };
static struct hist fh[FIRE_MODES];
static struct raw latch_log, txstart_log;
static uint32_t fire_missed, fire_timeout, fire_nopush, fire_mode;
static uint32_t tx_timed, tx_late, tx_untimed, tx_unstamped;
int32_t prut_last_txstart = INT32_MIN;

static void raw_add(struct raw* r, int32_t v) { r->v[r->n++ % RAW] = v; }

static int raw_text(const struct raw* r, char* buf, int max) {
  struct ob o = {buf, buf + max};
  uint32_t have = r->n < RAW ? r->n : RAW;
  for (uint32_t i = r->n - have; i != r->n; i++) {
    ob_d(&o, i); ob_s(&o, " ");
    ob_d(&o, r->v[i % RAW]); ob_s(&o, "\n");
  }
  return (int)(o.p - buf);
}

static void hist_add(struct hist* h, int32_t v) {
  if (!h->n) { h->min = h->max = v; }
  if (v < h->min) h->min = v;
  if (v > h->max) h->max = v;
  h->n++;
  int32_t i = v - h->base;
  if (i < 0) h->under++;
  else if (i >= HIST) h->over++;
  else h->bin[i]++;
}

static int wait_res(uint32_t seq, struct pru_res* r, uint32_t us) {
  uint32_t t0 = ticks(), lim = us * (tick_hz / 1000000);
  while (!pru_poll(seq, r))
    if ((uint32_t)(ticks() - t0) > lim) return 0;
  return 1;
}

void prut_init(void) {
  fh[FIRE_LOCAL].base = 0;
  fh[FIRE_OCP_RAM].base = 0;
  fh[FIRE_CPTS].base = 0;
  pru_kfilt_reset(&kf);
  init_err = pru_init();
}

void prut_poll(void) {
  if (init_err) return;
  struct pru_pps p;
  if (pru_pps(&p) == 1 && p.count != pps_last_count) {
    int in_step = pps_seen && p.count == pps_last_count + 1;
    if (in_step) pps_delta = p.cap - pps_last_cap;
    tb_pps(p.cap, in_step);
    pps_last_count = p.count;
    pps_last_cap = p.cap;
    pps_seen = 1;
    ppslog.e[ppslog.n % PPS_LOG].count = p.count;
    ppslog.e[ppslog.n % PPS_LOG].cap = p.cap;
    ppslog.e[ppslog.n % PPS_LOG].det = p.det;
    ppslog.e[ppslog.n % PPS_LOG].k = have_k ? k_now : 0;
    /* the edge on the CPTS counter; c_ref is at most a second old */
    uint32_t rem = 0;
    ppslog.e[ppslog.n % PPS_LOG].cpts = have_k ? pru_tsctr_to_cpts(p.cap, 0, k_now, c_ref, &rem) : 0;
    ppslog.e[ppslog.n % PPS_LOG].rem = rem;
    ppslog.e[ppslog.n % PPS_LOG].sync_n = meas_sync_n();
    ppslog.n++;
  }
  struct pru_tcxo t;
  if (pru_tcxo(&t) == 1 && t.edges != tc_last_edges) {
    tcxo_event(t.edges, t.tsctr);
    if (tc_snaps && t.edges == tc_last_edges + P0_SNAP_EDGES) {
      tc_delta = t.tsctr - tc_last_tsctr;
      if (tc_delta < tc_min) tc_min = tc_delta;
      if (tc_delta > tc_max) tc_max = tc_delta;
    } else if (tc_snaps) {
      tc_bad_step++; /* this loop was away for more than one snapshot (7.8 ms) */
    }
    tc_last_edges = t.edges;
    tc_last_tsctr = t.tsctr;
    tc_tmo = t.tmo;
    tc_glitch = t.glitch;
    tc_snaps++;
  }
}

static void bridge_once(void) {
  struct pru_res r;
  uint32_t c;
  cpts_push_clear();
  uint32_t seq = pru_bridge();
  if (!seq || !wait_res(seq, &r, 200) || r.status != P1_ST_OK) { br_fail++; return; }
  if (!cpts_push_get(&c)) { br_nopush++; return; }
  uint32_t w = r.res[2] - r.res[0], w12 = r.res[1] - r.res[0];
  if (w < br_w_min) br_w_min = w;
  if (w > br_w_max) br_w_max = w;
  if (w12 < br_w12_min) br_w12_min = w12;
  if (w12 > br_w12_max) br_w12_max = w12;
  c_ref = c;
  if (pru_kfilt_add(&kf, c, r.res[0], r.res[2]) == 0) br_ok++;
}

static void fire_once(int mode) {
  static const uint32_t addr[FIRE_MODES] = {FIRE_ADDR_LOCAL, FIRE_ADDR_OCP_RAM, FIRE_ADDR_TS_PUSH};
  struct pru_res r;
  if (mode == FIRE_CPTS) cpts_push_clear();
  uint32_t target = pru_tsctr() + FIRE_LEAD;
  uint32_t seq = pru_fire(target, addr[mode], 1, 0);
  if (!seq) { fire_timeout++; return; }
  /* nothing else on the bus PRU1 writes through until it has */
  delay_us(FIRE_LEAD / 200 + 10);
  if (!wait_res(seq, &r, 1000)) { pru_abort(seq); fire_timeout++; return; }
  if (r.status != P1_ST_OK) { fire_missed++; return; }
  /* ticks from the target to the read that follows the write */
  hist_add(&fh[mode], (int32_t)(r.res[1] - target));
  if (mode != FIRE_CPTS || !have_k) return;
  uint32_t c, rem;
  if (!cpts_push_get(&c)) { fire_nopush++; return; }
  /* ns from the target to the instant the CPTS latched the push */
  uint32_t t = pru_cpts_to_tsctr(c, k_now, target, &rem);
  raw_add(&latch_log, (int32_t)(t - target) * 5 + (int32_t)rem);
}

uint32_t prut_target(uint32_t lead_us) { return pru_tsctr() + lead_us * 200u; }

/* How long before its time PRU1 was handed each start, us: what the leads rest on. */
static int32_t margin_min = INT32_MAX, margin_last_late;
static uint32_t margin_hist[5]; /* late, under 10, 20, 40, more */

static void margin(int32_t left) {
  int32_t us = left / 200;
  if (us < margin_min) margin_min = us;
  if (left <= 0) margin_last_late = us;
  margin_hist[left <= 0 ? 0 : us < 10 ? 1 : us < 20 ? 2 : us < 40 ? 3 : 4]++;
}

/* The frame is armed (descriptor d); start it at `target`. */
static int send_at(const uint8_t* frame, int len, uint32_t d, uint32_t target, uint32_t* tx_cpts, int* stamped) {
  struct pru_res r = {0, {0, 0, 0, 0}};
  uint32_t seq = init_err ? 0 : pru_fire(target, cpsw_tx_hdp_addr(), d, 0);
  int timed = 0;
  if (seq) {
    int32_t left = (int32_t)(target - pru_tsctr());
    margin(left);
    if (left > 0) delay_us((uint32_t)left / 200 + 10);
    if (!wait_res(seq, &r, 1000)) pru_abort(seq), wait_res(seq, &r, 1000);
    timed = r.status == P1_ST_OK;
    if (!timed) tx_late++;
  }
  if (timed) tx_timed++;
  else { cpsw_tx_go(d); tx_untimed++; }
  if (cpsw_tx_wait()) return 0;
  *stamped = cpts_tx_stamp(frame, len, tx_cpts, 2000);
  if (!*stamped) { tx_unstamped++; return 1; }
  if (timed && have_k) {
    uint32_t rem, t = pru_cpts_to_tsctr(*tx_cpts, k_now, target, &rem);
    prut_last_txstart = (int32_t)(t - target) * 5 + (int32_t)rem;
    raw_add(&txstart_log, prut_last_txstart);
  }
  return timed ? 2 : 1;
}

int prut_send(const uint8_t* frame, int len, uint32_t target, uint32_t* tx_cpts, int* stamped) {
  *stamped = 0;
  prut_last_txstart = INT32_MIN;
  cpts_tx_flush();
  uint32_t d = cpsw_tx_arm(frame, len);
  if (!d) return 0;
  return send_at(frame, len, d, target, tx_cpts, stamped);
}

int prut_send_soon(const uint8_t* frame, int len, uint32_t* target, uint32_t* tx_cpts, int* stamped) {
  *stamped = 0;
  prut_last_txstart = INT32_MIN;
  cpts_tx_flush();
  uint32_t d = cpsw_tx_arm(frame, len);
  if (!d) return 0;
  *target = pru_tsctr() + TX_SOON_US * 200u;
  return send_at(frame, len, d, *target, tx_cpts, stamped);
}

int prut_latch_text(char* buf, int max) { return raw_text(&latch_log, buf, max); }
int prut_txstart_text(char* buf, int max) { return raw_text(&txstart_log, buf, max); }

void prut_second(void) {
  if (init_err) return;
  for (int i = 0; i < BRIDGES_PER_S; i++) bridge_once();
  uint32_t k, wmin, used;
  if (kf.n >= PRU_KF_MAX - BRIDGES_PER_S + 1 && pru_kfilt_get(&kf, 1, &k, &wmin, &used)) {
    if (!have_k) { k_first = k; k_dmin = k_dmax = 0; k_epochs++; }
    int32_t d = (int32_t)(k - k_first);
    if (d < k_dmin) k_dmin = d;
    if (d > k_dmax) k_dmax = d;
    k_now = k;
    k_wmin = wmin;
    k_used = used;
    k_sets++;
    have_k = 1;
    br_rej += kf.rejected;
    pru_kfilt_reset(&kf);
  }
  for (int i = 0; i < FIRES_PER_S; i++) {
    fire_once((int)fire_mode);
    fire_mode = (fire_mode + 1) % FIRE_MODES;
  }
}

void prut_k_reset(void) {
  have_k = 0;
  pru_kfilt_reset(&kf);
}

int prut_k(uint32_t* k) {
  *k = k_now;
  return have_k;
}

static void hist_text(struct ob* o, const char* name, const struct hist* h) {
  ob_s(o, name);
  ob_s(o, " n "); ob_d(o, h->n);
  ob_s(o, " min "); ob_d(o, h->min);
  ob_s(o, " max "); ob_d(o, h->max);
  ob_s(o, " under "); ob_d(o, h->under);
  ob_s(o, " over "); ob_d(o, h->over);
  ob_s(o, " from "); ob_d(o, h->base);
  ob_s(o, ":");
  for (int i = 0; i < HIST; i++) { ob_s(o, " "); ob_d(o, h->bin[i]); }
  ob_s(o, "\n");
}

int prut_text(char* buf, int max) {
  struct ob o = {buf, buf + max};
  ob_kv(&o, "pru_init", init_err);
  if (init_err) return (int)(o.p - buf);
  ob_kv(&o, "pru0_alive", pru_alive(0));
  ob_kv(&o, "pru1_alive", pru_alive(1));
  ob_kv(&o, "pps_count", pps_last_count);
  ob_kv(&o, "pps_delta_ticks", pps_delta);
  ob_kv(&o, "tcxo_snaps", tc_snaps);
  ob_kv(&o, "tcxo_edges", tc_last_edges);
  ob_kv(&o, "tcxo_delta", tc_delta);
  ob_kv(&o, "tcxo_delta_min", tc_min);
  ob_kv(&o, "tcxo_delta_max", tc_max);
  ob_kv(&o, "tcxo_missed_snaps", tc_bad_step);
  ob_kv(&o, "tcxo_tmo", tc_tmo);
  ob_kv(&o, "tcxo_glitch", tc_glitch);
  ob_kv(&o, "bridge_ok", br_ok);
  ob_kv(&o, "bridge_fail", br_fail);
  ob_kv(&o, "bridge_nopush", br_nopush);
  ob_kv(&o, "bridge_rejected", br_rej + kf.rejected);
  ob_kv(&o, "bridge_w13_min", br_w_min);
  ob_kv(&o, "bridge_w13_max", br_w_max);
  ob_kv(&o, "bridge_w12_min", br_w12_min);
  ob_kv(&o, "bridge_w12_max", br_w12_max);
  ob_kv(&o, "k_have", have_k);
  ob_kv(&o, "k_ns", k_now);
  ob_kv(&o, "k_sets", k_sets);
  ob_kv(&o, "k_epochs", k_epochs);
  ob_kv(&o, "k_wmin", k_wmin);
  ob_kv(&o, "k_used", k_used);
  ob_kv(&o, "k_drift_min", k_dmin);
  ob_kv(&o, "k_drift_max", k_dmax);
  ob_kv(&o, "fire_missed", fire_missed);
  ob_kv(&o, "fire_timeout", fire_timeout);
  ob_kv(&o, "fire_nopush", fire_nopush);
  hist_text(&o, "fire_local_ticks", &fh[FIRE_LOCAL]);
  hist_text(&o, "fire_ocp_ram_ticks", &fh[FIRE_OCP_RAM]);
  hist_text(&o, "fire_cpts_ticks", &fh[FIRE_CPTS]);
  ob_kv(&o, "tx_timed", tx_timed);
  ob_kv(&o, "tx_late", tx_late);
  ob_kv(&o, "tx_margin_min_us", margin_min == INT32_MAX ? 0 : margin_min);
  ob_kv(&o, "tx_margin_last_late_us", margin_last_late);
  ob_kv(&o, "tx_margin_late", margin_hist[0]);
  ob_kv(&o, "tx_margin_under10", margin_hist[1]);
  ob_kv(&o, "tx_margin_under20", margin_hist[2]);
  ob_kv(&o, "tx_margin_under40", margin_hist[3]);
  ob_kv(&o, "tx_margin_over40", margin_hist[4]);
  ob_kv(&o, "tx_untimed", tx_untimed);
  ob_kv(&o, "tx_unstamped", tx_unstamped);
  return (int)(o.p - buf);
}

int prut_pps_text(char* buf, int max) {
  struct ob o = {buf, buf + max};
  uint32_t have = ppslog.n < PPS_LOG ? ppslog.n : PPS_LOG;
  for (uint32_t i = ppslog.n - have; i != ppslog.n; i++) {
    ob_d(&o, i); ob_s(&o, " ");
    ob_d(&o, ppslog.e[i % PPS_LOG].count); ob_s(&o, " ");
    ob_d(&o, ppslog.e[i % PPS_LOG].cap); ob_s(&o, " ");
    ob_d(&o, ppslog.e[i % PPS_LOG].det); ob_s(&o, " ");
    ob_d(&o, ppslog.e[i % PPS_LOG].k); ob_s(&o, " ");
    ob_d(&o, ppslog.e[i % PPS_LOG].cpts); ob_s(&o, " ");
    ob_d(&o, ppslog.e[i % PPS_LOG].rem); ob_s(&o, " ");
    ob_d(&o, ppslog.e[i % PPS_LOG].sync_n); ob_s(&o, "\n");
  }
  return (int)(o.p - buf);
}
