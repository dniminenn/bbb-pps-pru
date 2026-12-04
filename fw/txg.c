// SPDX-License-Identifier: MIT-0
#include "txg.h"

#define TICK_NS 5
#define MIN_SAMPLES 24

void txg_reset(struct txg* g) {
  g->lmin = 0;
  g->samples = 0;
  g->rate_q8 = 0;
  g->planned = g->on_slot = g->off_slot = 0;
  g->last_err = 0;
}

void txg_learn(struct txg* g, int32_t latency) {
  /* starts are spread evenly over one period above the ready time */
  if (!g->samples || latency < g->lmin) g->lmin = latency;
  g->samples++;
}

int txg_ready(const struct txg* g) { return g->samples >= MIN_SAMPLES; }

/* x mod 80 in 0..79, for any x */
static int32_t mod_p(int32_t x) {
  x %= TXG_PERIOD;
  return x < 0 ? x + TXG_PERIOD : x;
}

static int32_t drift(const struct txg* g, uint32_t ticks) {
  return (int32_t)(((int64_t)g->rate_q8 * ticks) >> 24);
}

uint32_t txg_plan(const struct txg* g, int32_t first, uint32_t min_ticks, int32_t* latency) {
  uint32_t best = min_ticks;
  int32_t best_off = TXG_PERIOD;
  /* 16 ticks are one period: one of them puts ready nearest the middle */
  for (uint32_t d = min_ticks; d < min_ticks + TXG_PERIOD / TICK_NS; d++) {
    int32_t ready = (int32_t)(d * TICK_NS) + g->lmin;
    int32_t slack = mod_p(first + drift(g, d) - ready);
    int32_t off = slack > TXG_PERIOD / 2 ? slack - TXG_PERIOD / 2 : TXG_PERIOD / 2 - slack;
    if (off < best_off) {
      best_off = off;
      best = d;
      *latency = g->lmin + slack;
    }
  }
  return best;
}

void txg_result(struct txg* g, int32_t planned, int32_t latency, uint32_t ticks) {
  int32_t err = latency - planned;
  g->planned++;
  g->last_err = err;
  if (err > TXG_PERIOD / 2 || err < -TXG_PERIOD / 2) {
    g->off_slot++;
    return;
  }
  g->on_slot++;
  /* the grid was err ns from where it was expected after `ticks` */
  if (ticks) g->rate_q8 += (int32_t)((((int64_t)err << 24) / (int64_t)ticks) >> 3);
}
