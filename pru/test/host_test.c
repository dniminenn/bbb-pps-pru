// SPDX-License-Identifier: MIT-0
// Host tests: the CPTS/TSCTR arithmetic against a 64-bit reference, and both
// PRU programs, as assembled, run cycle by cycle against the ARM-side code.
#include "../pru_abi.h"
#include "../pru_images.h"
#include "../pru_proto.h"
#include "../pru_time.h"
#include "prusim.h"
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TX0_HDP 0x4A100A00u /* CPDMA STATERAM TX0_HDP, TRM 14.5.5.1 */

static int failures;
#define CHECK(c, ...)                                         \
  do {                                                        \
    if (!(c)) {                                               \
      failures++;                                             \
      if (failures < 20) {                                    \
        printf("FAIL %s:%d: %s: ", __FILE__, __LINE__, #c);   \
        printf(__VA_ARGS__);                                  \
        printf("\n");                                         \
      }                                                       \
    }                                                         \
  } while (0)

static uint64_t rs = 0x9E3779B97F4A7C15u;
static uint64_t rnd(void) {
  rs ^= rs << 13;
  rs ^= rs >> 7;
  rs ^= rs << 17;
  return rs;
}
static uint32_t rnd_in(uint32_t lo, uint32_t hi) { return lo + (uint32_t)(rnd() % (hi - lo + 1)); }

static int64_t floordiv(int64_t a, int64_t b) {
  int64_t q = a / b;
  return (a % b != 0 && (a < 0) != (b < 0)) ? q - 1 : q;
}

/* ---- arithmetic ---------------------------------------------------------- */

static void test_fdiv5(void) {
  static const int32_t edge[] = {0, 1, -1, 4, 5, -5, -6, 2147483647, -2147483647 - 1,
                                 -2147483647, 2147483646, -2147483645, -2147483644};
  for (unsigned i = 0; i < sizeof edge / sizeof edge[0] + 2000000; i++) {
    int32_t x = i < sizeof edge / sizeof edge[0] ? edge[i] : (int32_t)rnd();
    uint32_t r;
    int32_t q = pru_fdiv5(x, &r);
    int64_t eq = floordiv(x, 5);
    CHECK(q == eq && (int64_t)r == (int64_t)x - 5 * eq, "x=%d q=%d r=%u", x, q, r);
  }
}

/* A common time X in ns; TSCTR = floor((X - offT)/5), CPTS = floor((X - offC)/4),
 * so K = offT - offC. */
static void test_convert(void) {
  for (int i = 0; i < 2000000; i++) {
    int64_t offT = (int64_t)(rnd() % 100000000000ull);
    int64_t offC = (int64_t)(rnd() % 100000000000ull);
    uint32_t k = (uint32_t)(offT - offC);
    int64_t x = (int64_t)(rnd() % 400000000000000ull) + 200000000000ll; /* ~days: many wraps */
    int64_t xr = x + (int64_t)(rnd() % 4294000000ull) - 2147000000ll;   /* reference near it */
    uint32_t c = (uint32_t)floordiv(x - offC, 4);
    uint32_t t_ref = (uint32_t)floordiv(xr - offT, 5);
    uint32_t rem;
    uint32_t t = pru_cpts_to_tsctr(c, k, t_ref, &rem);
    int64_t ns = 4 * floordiv(x - offC, 4) + offC - offT; /* what the CPTS count says */
    CHECK(t == (uint32_t)floordiv(ns, 5) && rem == (uint32_t)(ns - 5 * floordiv(ns, 5)),
          "c->t i=%d", i);

    uint32_t tt = (uint32_t)floordiv(x - offT, 5);
    uint32_t tn = (uint32_t)(x - offT - 5 * floordiv(x - offT, 5));
    uint32_t c_ref = (uint32_t)floordiv(xr - offC, 4);
    uint32_t cc = pru_tsctr_to_cpts(tt, tn, k, c_ref, &rem);
    CHECK(cc == c && rem == (uint32_t)(x - offC - 4 * floordiv(x - offC, 4)), "t->c i=%d", i);
  }
  /* the edges of the window */
  uint32_t rem;
  CHECK(pru_cpts_to_tsctr(0, 0, 0, &rem) == 0 && rem == 0, "zero");
  uint32_t t = pru_cpts_to_tsctr(536870911u, 0, 0, &rem); /* 2^31 - 4 ns ahead */
  CHECK(t == 429496728u && rem == 4, "far edge t=%u rem=%u", t, rem);
  t = pru_cpts_to_tsctr(0xE0000000u, 0, 0, &rem); /* 2^31 ns behind */
  CHECK(t == (uint32_t)-429496730 && rem == 2, "near edge t=%u rem=%u", t, rem);
}

static void test_extend(void) {
  uint64_t ext = 0xFFFFFF00u, truth = ext;
  for (int i = 0; i < 100000; i++) {
    truth += rnd() % 0x7FFFFFFFu;
    ext = pru_extend(ext, (uint32_t)truth);
    CHECK(ext == truth, "i=%d", i);
  }
}

static void test_kfilt_synthetic(void) {
  for (int run = 0; run < 2000; run++) {
    struct pru_kfilt f;
    pru_kfilt_reset(&f);
    int64_t offT = (int64_t)(rnd() % 100000000000ull), offC = (int64_t)(rnd() % 100000000000ull);
    uint32_t ktrue = (uint32_t)(offT - offC);
    int64_t x = (int64_t)(rnd() % 400000000000000ull) + 200000000000ll;
    int64_t dev2[PRU_KF_MAX];
    uint32_t ws[PRU_KF_MAX], wlo = 1000;
    for (int i = 0; i < PRU_KF_MAX; i++) {
      x += (int64_t)(rnd() % 3000000000ull); /* wraps both counters over the run */
      int64_t t_push = floordiv(x - offT, 5);
      uint32_t w = rnd_in(40, 60);
      int64_t t1u = t_push - w / 2; /* push at the bracket centre, to the tick */
      uint32_t t1 = (uint32_t)t1u, t3 = t1 + w;
      int64_t cu = floordiv(x - offC, 4);
      CHECK(pru_kfilt_add(&f, (uint32_t)cu, t1, t3) == 0, "add");
      /* 2 * (4c - 5 * centre - K), exactly, from unwrapped values */
      dev2[i] = 8 * cu - 10 * t1u - 5 * (int64_t)w - 2 * (offT - offC);
      ws[i] = w;
      if (w < wlo) wlo = w;
    }
    int64_t sum = 0;
    int n = 0;
    for (int i = 0; i < PRU_KF_MAX; i++)
      if (ws[i] <= wlo + 2) {
        sum += dev2[i];
        n++;
      }
    uint32_t k, wmin, used;
    CHECK(pru_kfilt_get(&f, 2, &k, &wmin, &used) == 1, "get");
    CHECK(used == (uint32_t)n && wmin == wlo, "used %u n %d", used, n);
    /* sum/n is mean(2*(4c - 5*t_centre) - 2*K) + 2*K: compare the mean deviation */
    int64_t mean2 = sum / n; /* half ns, mean of 2*(K_sample - K) */
    int32_t dev = (int32_t)(k - ktrue);
    CHECK(dev * 2 - mean2 >= -1 && dev * 2 - mean2 <= 1, "run %d dev %d mean2 %" PRId64, run,
          dev, mean2);
    /* push at the centre within a tick and CPTS quantization: K within 7 ns */
    CHECK(dev >= -7 && dev <= 7, "run %d dev %d", run, dev);
  }
  struct pru_kfilt f;
  pru_kfilt_reset(&f);
  CHECK(pru_kfilt_add(&f, 100, 1000, 999) == -1 && f.rejected == 1, "inverted bracket");
  uint32_t k, w, u;
  CHECK(pru_kfilt_get(&f, 0, &k, &w, &u) == 0, "empty");
}

/* ---- simulated PRUs ---------------------------------------------------------- */

struct world {
  struct sim s;
  uint32_t dram[0x2000 / 4];
  uint32_t ecap_pre_max, ecap_post, dram_pre_max;
  /* PRU0 32 kHz input */
  double per, phase;
  int stuck_on;
  uint64_t stuck_from, stuck_to;
  uint64_t hi_glitch[16], lo_glitch[16]; /* starts of 40-cycle pulses */
  int n_hi, n_lo;
  /* PRU1 OCP log */
  int n_w;
  uint32_t w_addr[8], w_val[8];
  uint64_t w_issue[8], w_done[8];
  uint32_t ocp_post_min, ocp_post_max;
};

static struct world* W(struct sim* s) { return (struct world*)s->ctx; }

static void cost(struct sim* s, int kind, int write, uint32_t addr, uint32_t* pre, uint32_t* post) {
  struct world* w = W(s);
  (void)addr;
  switch (kind) {
    case SIM_ECAP:
      *pre = rnd_in(0, w->ecap_pre_max);
      *post = write ? 1 : w->ecap_post;
      break;
    case SIM_DRAM:
      *pre = rnd_in(0, w->dram_pre_max);
      *post = write ? 1 : 2;
      break;
    case SIM_CFG:
      *pre = 0;
      *post = 3;
      break;
    default:
      *pre = rnd_in(0, 20);
      *post = rnd_in(w->ocp_post_min, w->ocp_post_max);
      break;
  }
}

/* falling edge k at ceil(phase + k*per); low for the first half period */
static int pin16(struct sim* s, uint64_t cyc) {
  struct world* w = W(s);
  if (w->stuck_on && cyc >= w->stuck_from && cyc < w->stuck_to) return 1;
  for (int i = 0; i < w->n_hi; i++)
    if (cyc >= w->hi_glitch[i] && cyc < w->hi_glitch[i] + 40) return 1;
  for (int i = 0; i < w->n_lo; i++)
    if (cyc >= w->lo_glitch[i] && cyc < w->lo_glitch[i] + 40) return 0;
  double t = ((double)cyc - w->phase) / w->per;
  double f = t - (double)(int64_t)t;
  if (t < 0) return 1;
  return f >= 0.5;
}

static uint32_t ocp_read(struct sim* s, uint32_t addr) {
  (void)s;
  return addr == CPTS_BASE + CPTS_CONTROL ? 1u : 0xDEAD0000u | (addr & 0xFFFF);
}

static void ocp_write(struct sim* s, uint32_t addr, uint32_t val, uint64_t issue, uint64_t done) {
  struct world* w = W(s);
  if (w->n_w < 8) {
    w->w_addr[w->n_w] = addr;
    w->w_val[w->n_w] = val;
    w->w_issue[w->n_w] = issue;
    w->w_done[w->n_w] = done;
  }
  w->n_w++;
}

static void world_init(struct world* w, int core, uint32_t tsctr0) {
  memset(w, 0, sizeof *w);
  if (core) sim_init(&w->s, pru1_text, pru1_text_words, (uint8_t*)w->dram);
  else sim_init(&w->s, pru0_text, pru0_text_words, (uint8_t*)w->dram);
  w->s.ctx = w;
  w->s.tsctr0 = tsctr0;
  w->s.h = (struct sim_hooks){cost, pin16, ocp_read, ocp_write};
  w->ecap_post = 3;
  w->ocp_post_min = 30;
  w->ocp_post_max = 60;
  w->per = 200e6 / 32768.0;
  w->phase = 1000.5;
}

static void run_steps(struct world* w, int n) {
  for (int i = 0; i < n; i++)
    if (sim_step(&w->s)) {
      CHECK(0, "simulator stopped, pc %u", w->s.pc);
      exit(1);
    }
}

static uint32_t now(struct world* w) { return sim_tsctr(&w->s, w->s.cyc); }

/* ---- PRU1 ------------------------------------------------------------------- */

static int run_until_ack(struct world* w, uint32_t seq, struct pru_res* r, long max) {
  for (long i = 0; i < max; i++) {
    if (pru_mbox_poll(w->dram, seq, r)) return 1;
    run_steps(w, 1);
  }
  return 0;
}

static void boot1(struct world* w) {
  for (int i = 0; i < 10000 && w->dram[P1_MAGIC / 4] != P1_MAGIC_VAL; i++) run_steps(w, 1);
  CHECK(w->dram[P1_MAGIC / 4] == P1_MAGIC_VAL, "PRU1 magic");
  CHECK(w->dram[P1_OCP_OK / 4] == 1, "OCP ok");
  CHECK((w->s.syscfg & (1u << SYSCFG_STANDBY_INIT_BIT)) == 0, "STANDBY_INIT cleared");
}

static void test_fire(void) {
  for (uint32_t post = 1; post <= 4; post++) {
    struct world* w = calloc(1, sizeof *w);
    world_init(w, 1, 0xFFF00000u); /* TSCTR wraps during the run */
    w->ecap_post = post;
    w->ecap_pre_max = 6;
    w->dram_pre_max = 3;
    boot1(w);
    int ok = 0, missed = 0, at_min = 1 << 30, at_max = -(1 << 30), min_ok_lead = 1 << 30,
        max_missed_lead = -1;
    for (int trial = 0; trial < 20000; trial++) {
      run_steps(w, (int)rnd_in(0, 300));
      uint32_t lead = trial % 4 == 0 ? rnd_in(0, 120) : rnd_in(0, 20000);
      uint32_t target = now(w) + lead;
      w->n_w = 0;
      uint32_t seq = pru_mbox_send(w->dram, P1_OP_FIRE, target, TX0_HDP, trial,
                                   trial & 1);
      CHECK(seq != 0, "send");
      CHECK(pru_mbox_send(w->dram, P1_OP_PING, 0, 0, 0, 0) == 0, "busy refused");
      struct pru_res r;
      CHECK(run_until_ack(w, seq, &r, 100000), "ack");
      int32_t slack = (int32_t)(target - r.res[0]); /* target minus the timing read */
      if (r.status == P1_ST_OK) {
        ok++;
        CHECK(w->n_w == 1 && w->w_addr[0] == TX0_HDP && w->w_val[0] == (uint32_t)trial,
              "one write");
        int32_t at = (int32_t)(sim_tsctr(&w->s, w->w_issue[0]) - target);
        CHECK(at == (int32_t)post, "write issued %d ticks after target, want %u (lead %u)", at, post,
              lead);
        if (at < at_min) at_min = at;
        if (at > at_max) at_max = at;
        if ((int)lead < min_ok_lead) min_ok_lead = (int)lead;
        CHECK(slack >= P1_FIRE_LEAD && slack <= P1_FIRE_COARSE, "slack %d", slack);
        CHECK((int32_t)(r.res[1] - sim_tsctr(&w->s, w->w_done[0])) >= 0, "t_after after the write");
        if (trial & 1) {
          CHECK(r.res[3] == (0xDEAD0000u | (TX0_HDP & 0xFFFF)), "read back");
          CHECK((int32_t)(r.res[2] - r.res[1]) > 0, "t_rb after t_after");
        } else {
          CHECK(r.res[2] == 0 && r.res[3] == 0, "no read back");
        }
      } else {
        missed++;
        CHECK(r.status == P1_ST_MISSED, "status %u", r.status);
        CHECK(w->n_w == 0, "a missed fire wrote");
        CHECK(slack < P1_FIRE_LEAD, "missed with slack %d", slack);
        CHECK(lead < 200, "missed a target %u ahead", lead);
        if ((int)lead > max_missed_lead) max_missed_lead = (int)lead;
      }
    }
    CHECK(ok > 15000 && missed > 100, "ok %d missed %d", ok, missed);
    printf("fire: eCAP read post-sample %u: %d fired, write issued at target+%d..%d; %d missed "
           "(leads up to %d ticks; shortest lead fired %d)\n",
           post, ok, at_min, at_max, missed, max_missed_lead, min_ok_lead);

    /* a target in the past, by up to half the counter */
    w->n_w = 0;
    uint32_t seq = pru_mbox_send(w->dram, P1_OP_FIRE, now(w) - 0x7FFF0000u, TX0_HDP, 1, 0);
    struct pru_res r;
    CHECK(run_until_ack(w, seq, &r, 1000) && r.status == P1_ST_MISSED && w->n_w == 0, "past");

    /* local address: no bus, so the read after it is constant too */
    w->ecap_pre_max = 0;
    w->dram_pre_max = 0;
    for (int i = 0; i < 200; i++) {
      run_steps(w, (int)rnd_in(0, 300));
      uint32_t target = now(w) + rnd_in(200, 5000);
      seq = pru_mbox_send(w->dram, P1_OP_FIRE, target, 0x100, 0x55, 0);
      CHECK(run_until_ack(w, seq, &r, 100000) && r.status == P1_ST_OK, "local");
      CHECK(r.res[1] - target == post + 1, "local t_after - target = %u", r.res[1] - target);
      CHECK(w->dram[0x100 / 4] == 0x55, "local write");
      w->dram[0x100 / 4] = 0;
    }
    free(w);
  }
}

static void test_mbox_misc(void) {
  struct world* w = calloc(1, sizeof *w);
  world_init(w, 1, 0);
  w->ecap_pre_max = 2;
  boot1(w);
  struct pru_res r;
  uint32_t seq = pru_mbox_send(w->dram, P1_OP_PING, 0, 0, 0, 0);
  CHECK(seq == 1 && run_until_ack(w, seq, &r, 1000) && r.status == P1_ST_OK, "ping");
  seq = pru_mbox_send(w->dram, 9, 0, 0, 0, 0);
  CHECK(run_until_ack(w, seq, &r, 1000) && r.status == P1_ST_BADOP, "bad op");

  /* a far target waits, keeps the alive word moving, and gives up when told */
  w->n_w = 0;
  seq = pru_mbox_send(w->dram, P1_OP_FIRE, now(w) + 100000000u, TX0_HDP, 1, 0);
  run_steps(w, 5000);
  uint32_t a = w->dram[P1_ALIVE / 4];
  run_steps(w, 5000);
  CHECK(w->dram[P1_ALIVE / 4] != a, "alive while waiting");
  CHECK(!pru_mbox_poll(w->dram, seq, &r), "still waiting");
  pru_mbox_abort(w->dram, seq);
  CHECK(run_until_ack(w, seq, &r, 1000) && r.status == P1_ST_ABORTED && w->n_w == 0, "abort");

  /* sequence numbers skip 0 across the wrap; the PRU follows any value */
  w->dram[P1_REQ / 4] = w->dram[P1_ACK / 4] = 0xFFFFFFFFu;
  seq = pru_mbox_send(w->dram, P1_OP_PING, 0, 0, 0, 0);
  CHECK(seq == 1, "skip 0: %u", seq);
  CHECK(run_until_ack(w, seq, &r, 1000) && r.status == P1_ST_OK, "after wrap");
  free(w);
}

/* CPTS modelled from the same 1 GHz grid: count = floor((5*TSCTR_ns + K)/4) */
static void test_bridge(void) {
  struct world* w = calloc(1, sizeof *w);
  world_init(w, 1, 0xF0000000u);
  w->ecap_pre_max = 4;
  w->dram_pre_max = 2;
  w->ocp_post_min = 40;
  w->ocp_post_max = 80;
  boot1(w);
  uint32_t ktrue = (uint32_t)rnd();
  struct pru_kfilt f;
  pru_kfilt_reset(&f);
  uint32_t lastw = 0xFFFFFFFFu;
  int32_t a[PRU_KF_MAX];
  uint32_t ws[PRU_KF_MAX];
  for (int i = 0; i < 4000; i++) {
    run_steps(w, (int)rnd_in(0, 5000));
    w->n_w = 0;
    uint32_t seq = pru_mbox_send(w->dram, P1_OP_BRIDGE, 0, 0, 0, 0);
    struct pru_res r;
    CHECK(run_until_ack(w, seq, &r, 10000) && r.status == P1_ST_OK, "bridge");
    CHECK(w->n_w == 1 && w->w_addr[0] == CPTS_BASE + CPTS_TS_PUSH && w->w_val[0] == 1, "push");
    CHECK(r.res[3] == 1, "CPTS_CONTROL");
    uint32_t tp = sim_tsctr(&w->s, w->w_done[0]); /* the push lands when the write completes */
    uint32_t t1 = r.res[0], t2 = r.res[1], t3 = r.res[2];
    CHECK((int32_t)(tp - t1) > 0 && (int32_t)(t3 - tp) > 0, "bracket");
    CHECK((int32_t)(t2 - t1) > 0 && (int32_t)(t3 - t2) > 0, "order");
    uint32_t c = (uint32_t)((5 * (uint64_t)tp + ktrue) >> 2);
    uint32_t rem, tc = pru_cpts_to_tsctr(c, ktrue, t1, &rem);
    CHECK(tc == tp || (tc == tp - 1 && rem >= 1), "converted push %u vs %u", tc, tp);
    if (f.n < PRU_KF_MAX) {
      a[f.n] = (int32_t)(4u * c - 5u * t1 - ktrue);
      ws[f.n] = t3 - t1;
      CHECK(pru_kfilt_add(&f, c, t1, t3) == 0, "add");
    }
    if (t3 - t1 < lastw) lastw = t3 - t1;
  }
  uint32_t k, wmin, used;
  CHECK(pru_kfilt_get(&f, 0, &k, &wmin, &used) == 1 && used >= 1, "kfilt");
  /* the same mean from the samples, in half ns: 2*(a - 2.5*w) */
  int64_t sum = 0;
  for (uint32_t i = 0; i < f.n; i++)
    if (ws[i] == wmin) sum += 2 * (int64_t)a[i] - 5 * (int64_t)ws[i];
  int32_t dev = (int32_t)(k - ktrue);
  CHECK(2 * dev - sum / (int64_t)used >= -1 && 2 * dev - sum / (int64_t)used <= 1,
        "filter %d vs reference %" PRId64 "/2", dev, sum / (int64_t)used);
  printf("bridge: 4000 brackets held the push; narrowest %u ticks; K at the bracket centre is "
         "off by %d ns here (bus asymmetry)\n",
         lastw, dev);
  free(w);
}

/* ---- PRU0 ------------------------------------------------------------------- */

struct pps_truth {
  uint64_t at[64];
  int n;
};

static void boot0(struct world* w) {
  for (int i = 0; i < 1000 && w->dram[P0_MAGIC / 4] != P0_MAGIC_VAL; i++) run_steps(w, 1);
  CHECK(w->dram[P0_MAGIC / 4] == P0_MAGIC_VAL, "PRU0 magic");
  CHECK(w->s.ecctl1 == ECAP_ECCTL1_VAL && w->s.ecctl2 == ECAP_ECCTL2_VAL, "eCAP setup");
}

/* the reader steps PRU0 a random number of instructions before every load */
struct rd {
  struct world* w;
  int max;
};
static uint32_t rd_ld(void* ctx, uint32_t off) {
  struct rd* r = ctx;
  run_steps(r->w, (int)rnd_in(0, (uint32_t)r->max));
  return r->w->dram[off / 4];
}

static void test_pru0(int pre_max, int glitches, int stuck) {
  struct world* w = calloc(1, sizeof *w);
  world_init(w, 0, 0xFFC00000u);
  w->ecap_pre_max = (uint32_t)pre_max;
  w->dram_pre_max = 1;
  uint64_t end = 60000000; /* 0.3 s: ~9800 edges, TSCTR wraps */
  if (glitches) {
    /* high pulses inside low phases, low pulses late in high phases */
    for (int i = 0; i < 8; i++) {
      uint64_t k = 300 + 900 * (uint64_t)i;
      w->hi_glitch[w->n_hi++] = (uint64_t)(w->phase + k * w->per + 500);
      w->lo_glitch[w->n_lo++] = (uint64_t)(w->phase + (k + 0.5) * w->per + 1500);
    }
  }
  if (stuck) {
    w->stuck_on = 1;
    w->stuck_from = 20000000;
    w->stuck_to = 21000000; /* 5 ms */
  }
  /* PPS edges, many of them near 32 kHz edges */
  struct pps_truth pt = {.n = 0};
  for (uint64_t t = 3000000; t < end - 100000 && pt.n < 64; t += 937501) {
    uint64_t k = (uint64_t)((double)(t - 1000) / w->per);
    uint64_t at = pt.n % 2 ? (uint64_t)(w->phase + k * w->per) - rnd_in(0, 8) : t;
    pt.at[pt.n++] = at;
    sim_pps(&w->s, at);
  }
  boot0(w);

  /* every fall PRU0 must count: each high-to-low step of the pin, less the end
   * of a high glitch (that rise is rejected after the blanking) */
  static uint64_t fe[20000];
  int nfe = 0;
  int prev = pin16(&w->s, 0);
  for (uint64_t c = 1; c < end; c++) {
    int p = pin16(&w->s, c);
    if (prev && !p) {
      int skip = 0;
      for (int i = 0; i < w->n_hi; i++) skip |= c == w->hi_glitch[i] + 40;
      if (!skip && nfe < 20000) fe[nfe++] = c;
    }
    prev = p;
  }
  struct rd rd = {w, 40};
  uint32_t last_edges = 0, last_pps = 0;
  int snaps = 0, pps_seen = 0, lat_min = 1 << 30, lat_max = -1;
  while (w->s.cyc < end) {
    uint32_t out[4], seq;
    int e = pru_seq_copy_fn(rd_ld, &rd, P0_TC_SEQ, out, 4, 1000, &seq);
    if (e == 1 && out[0] != last_edges) {
      uint32_t edges = out[0];
      CHECK(edges % P0_SNAP_EDGES == 0 && edges > last_edges, "edges %u", edges);
      CHECK(edges <= (uint32_t)nfe, "more edges than the pin made");
      uint64_t ec = fe[edges - 1];
      int lat = (int32_t)(out[1] - sim_tsctr(&w->s, ec));
      int in_stuck = stuck && ec >= w->stuck_to && ec < w->stuck_to + 10;
      if (!in_stuck) {
        if (lat < lat_min) lat_min = lat;
        if (lat > lat_max) lat_max = lat;
      }
      CHECK(in_stuck || (lat >= 1 && lat <= 3 + pre_max), "edge %u latency %d", edges, lat);
      last_edges = edges;
      snaps++;
    }
    uint32_t p[3];
    e = pru_seq_copy_fn(rd_ld, &rd, P0_PPS_SEQ, p, 3, 1000, &seq);
    if (e == 1 && p[0] != last_pps) {
      CHECK(p[0] >= 1 && (int)p[0] <= pt.n, "pps count %u", p[0]);
      CHECK(p[1] == sim_tsctr(&w->s, pt.at[p[0] - 1]), "pps %u cap", p[0]);
      CHECK((int32_t)(p[2] - p[1]) > 0, "det after cap");
      last_pps = p[0];
      pps_seen++;
    }
  }
  /* settle and take the last of everything */
  uint32_t total = w->s.r[4 * 4] | w->s.r[4 * 4 + 1] << 8 | w->s.r[4 * 4 + 2] << 16 |
                   (uint32_t)w->s.r[4 * 4 + 3] << 24;
  int fe_now = 0;
  while (fe_now < nfe && fe[fe_now] + 10 < w->s.cyc) fe_now++;
  CHECK((int)total == fe_now || (int)total == fe_now + 1, "counted %u falls, pin made %d", total,
        fe_now);
  CHECK(last_pps == (uint32_t)pt.n || last_pps + 1 == (uint32_t)pt.n, "pps %u of %d", last_pps, pt.n);
  uint32_t tmo = w->dram[P0_TC_TMO / 4], gl = w->dram[P0_TC_GLITCH / 4];
  CHECK(!stuck || tmo == 1, "tmo %u", tmo);
  CHECK(stuck || tmo == 0, "tmo %u", tmo);
  CHECK((uint32_t)gl == (uint32_t)(glitches ? 8 : 0), "glitch %u", gl);
  printf("pru0: eCAP pre-stall <=%d%s%s: %d snapshots, %d pulses, %u falls counted of %d, "
         "edge-to-TSCTR latency %d..%d ticks\n",
         pre_max, glitches ? ", glitches" : "", stuck ? ", 5 ms stuck high" : "", snaps, pps_seen,
         total, fe_now, lat_min, lat_max);
  free(w);
}

/* The reader loads one word every 0..2 PRU instructions, so it keeps landing
 * inside the writers' few-cycle windows; a torn copy would show as a CAP1 that
 * belongs to another pulse, or a TSCTR that belongs to another edge. */
static int odd_seen;
static uint32_t rd_ld_count(void* ctx, uint32_t off) {
  uint32_t v = rd_ld(ctx, off);
  if ((off == P0_PPS_SEQ || off == P0_TC_SEQ) && (v & 1)) odd_seen++;
  return v;
}

static void test_seqlock(void) {
  struct world* w = calloc(1, sizeof *w);
  world_init(w, 0, 0);
  w->per = 1500.0; /* fast clock: a snapshot every 384000 cycles */
  w->phase = 700.25;
  w->ecap_pre_max = 2;
  uint64_t end = 30000000;
  static uint64_t pps[2000];
  int npps = 0;
  for (uint64_t t = 5000; t < end && npps < 2000; t += rnd_in(9000, 20000)) {
    pps[npps++] = t;
    sim_pps(&w->s, t);
  }
  boot0(w);
  struct rd rd = {w, 2};
  int good = 0, busy = 0, odd0;
  uint32_t last_edges = 0, last_tsctr = 0;
  odd_seen = 0;
  while (w->s.cyc < end - 30000) {
    uint32_t p[3], t[4], seq;
    int e = pru_seq_copy_fn(rd_ld_count, &rd, P0_PPS_SEQ, p, 3, 4, &seq);
    if (e == 1) {
      good++;
      CHECK(p[0] >= 1 && (int)p[0] <= npps && seq == 2 * p[0], "pps count %u seq %u", p[0], seq);
      CHECK(p[0] < 1 || (int)p[0] > npps || p[1] == sim_tsctr(&w->s, pps[p[0] - 1]), "torn pps %u",
            p[0]);
    } else if (e == -1) {
      busy++;
    }
    e = pru_seq_copy_fn(rd_ld_count, &rd, P0_TC_SEQ, t, 4, 4, &seq);
    if (e == 1) {
      good++;
      CHECK(t[0] % P0_SNAP_EDGES == 0 && seq == 2 * (t[0] / P0_SNAP_EDGES), "edges %u seq %u", t[0],
            seq);
      if (t[0] == last_edges) CHECK(t[1] == last_tsctr, "torn snapshot at %u", t[0]);
      /* successive snapshots are N periods apart, to within the poll jitter */
      if (t[0] == last_edges + P0_SNAP_EDGES && last_edges) {
        int32_t d = (int32_t)(t[1] - last_tsctr) - (int32_t)(P0_SNAP_EDGES * 1500);
        CHECK(d >= -6 && d <= 6, "spacing off by %d", d);
      }
      last_edges = t[0];
      last_tsctr = t[1];
    } else if (e == -1) {
      busy++;
    }
  }
  odd0 = odd_seen;
  CHECK(odd0 > 20, "the reader never caught a write in progress (%d)", odd0);
  printf("seqlock: %d consistent copies, %d reads caught a write in progress, %d gave up after "
         "4 tries\n",
         good, odd0, busy);
  free(w);
}

int main(void) {
  test_fdiv5();
  test_convert();
  test_extend();
  test_kfilt_synthetic();
  test_mbox_misc();
  test_fire();
  test_seqlock();
  test_bridge();
  test_pru0(0, 0, 0);
  test_pru0(3, 0, 0);
  test_pru0(0, 1, 0);
  test_pru0(2, 0, 1);
  if (failures) {
    printf("%d failure(s)\n", failures);
    return 1;
  }
  printf("all host tests passed\n");
  return 0;
}
