// SPDX-License-Identifier: MIT-0
#include "meas.h"
#include "config.h"
#include "lib.h"
#include "ptpm.h"

static struct meas_log sync_log, dreq_log;
static struct meas_stats st;
static uint8_t self_id[10], gm_id[10];
static const uint8_t* pinned;
static int have_gm, gm_age;
static struct { int valid; uint16_t seq; uint32_t ts; } sync_wait, dreq_wait;
static uint16_t dreq_seq;
static int (*our_clock)(uint32_t, uint32_t*, uint32_t*);

void meas_set_clock(int (*fn)(uint32_t, uint32_t*, uint32_t*)) { our_clock = fn; }

static void log_add(struct meas_log* l, uint16_t seq, uint32_t ts, const struct ptp_msg* m) {
  struct meas_pair* p = &l->p[l->n % MEAS_LOG];
  p->seq = seq;
  p->ts = ts;
  p->sec = m->sec;
  p->ns = m->ns;
  p->corr_ns = m->corr_ns;
  if (!our_clock || !our_clock(ts, &p->our_s, &p->our_f)) p->our_s = p->our_f = 0;
  l->n++;
}

void meas_init(const uint8_t mac[6], const uint8_t* gm) {
  ptp_port_id(self_id, mac);
  pinned = gm;
  have_gm = 0;
  sync_wait.valid = dreq_wait.valid = 0;
}

void meas_rx(const uint8_t* f, int len, int stamped, uint32_t ts) {
  struct ptp_msg m;
  if (!ptp_parse(f, len, CFG_MEAS_DOMAIN, &m)) return;
  switch (m.type) {
    case PTP_SYNC:
      if (pinned && memcmp(pinned, m.src, 8) != 0) return;
      st.syncs++;
      /* one grandmaster at a time: the first heard, until it falls silent */
      if (!have_gm) { memcpy(gm_id, m.src, 10); have_gm = 1; }
      if (memcmp(gm_id, m.src, 10) != 0) return;
      gm_age = 0;
      sync_wait.valid = 0;
      if (!m.two_step) return;
      if (!stamped) { st.sync_unstamped++; return; }
      sync_wait.valid = 1;
      sync_wait.seq = m.seq;
      sync_wait.ts = ts;
      break;
    case PTP_FOLLOW_UP:
      if (!have_gm || memcmp(gm_id, m.src, 10) != 0) return;
      st.follow_ups++;
      if (sync_wait.valid && sync_wait.seq == m.seq) {
        log_add(&sync_log, m.seq, sync_wait.ts, &m);
        st.sync_pairs++;
      }
      sync_wait.valid = 0;
      break;
    case PTP_DELAY_RESP:
      if (memcmp(m.req, self_id, 10) != 0) return;
      if (!have_gm || memcmp(gm_id, m.src, 10) != 0) return;
      st.dresp++;
      if (dreq_wait.valid && dreq_wait.seq == m.seq) {
        log_add(&dreq_log, m.seq, dreq_wait.ts, &m);
        st.dreq_pairs++;
      }
      dreq_wait.valid = 0;
      break;
    default:
      break;
  }
}

int meas_dreq_due(uint16_t* seq) {
  if (have_gm && ++gm_age > 10) have_gm = 0;
  if (!have_gm) return 0;
  *seq = ++dreq_seq;
  return 1;
}

void meas_dreq_sent(uint16_t seq, int stamped, uint32_t ts) {
  st.dreq_sent++;
  dreq_wait.valid = stamped;
  dreq_wait.seq = seq;
  dreq_wait.ts = ts;
  if (!stamped) st.dreq_unstamped++;
}

int meas_text(char* buf, int max, int delay) {
  const struct meas_log* l = delay ? &dreq_log : &sync_log;
  struct ob o = {buf, buf + max};
  uint32_t have = l->n < MEAS_LOG ? l->n : MEAS_LOG;
  for (uint32_t i = l->n - have; i != l->n; i++) {
    const struct meas_pair* p = &l->p[i % MEAS_LOG];
    ob_d(&o, i); ob_s(&o, " ");
    ob_d(&o, p->seq); ob_s(&o, " ");
    ob_d(&o, p->ts); ob_s(&o, " ");
    ob_d(&o, p->sec); ob_s(&o, " ");
    ob_d(&o, p->ns); ob_s(&o, " ");
    ob_d(&o, p->corr_ns); ob_s(&o, " ");
    ob_d(&o, p->our_s); ob_s(&o, " ");
    ob_d(&o, p->our_f); ob_s(&o, "\n");
  }
  return (int)(o.p - buf);
}

uint32_t meas_sync_n(void) { return sync_log.n; }

const struct meas_stats* meas_get_stats(void) { return &st; }
