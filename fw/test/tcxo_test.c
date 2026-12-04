// SPDX-License-Identifier: MIT-0
// Host test for the DS3231 holdover model taken from esp32-ntp, fed the way
// PRU0 publishes the 32 kHz: an edge count and the eCAP count at that edge.
#include "config.h"
#include "tcxo.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* 1 ppb of the capture rate, Q16 */
#define PPB_Q16 ((int64_t)TICK_HZ * 65536 / 1000000000)

static void test_tcxo(void) {
  memset(tcxo_get_table(), 0, sizeof(struct tcxo_table));
  tcxo_init();
  long double rate = TICK_HZ * (1.0L - 20.85e-6L);
  long double et = 1.5e-6L; /* TCXO fast by 1.5 ppm */
  long double period = 256.0L / (32768.0L * (1.0L + et)) * rate;
  long double ev = 12345.0L, now = 0;
  uint32_t edges = 0;
  int64_t fit_q16 = (int64_t)(rate * 65536.0L);
  for (int sec = 0; sec < 300; sec++) {
    now += rate;
    int n = 0;
    for (; ev < now; ev += period, n++) {
      edges += TCXO_EVENT_CYCLES;
      if (n % 3 != 1) tcxo_event(edges, (uint32_t)(uint64_t)floorl(ev)); /* the loop misses some */
    }
    tcxo_second(sec >= 20 && sec < 200 ? fit_q16 : 0, 1, 100);
    if (sec == 199) assert(tcxo_get_stats()->from == TCXO_FROM_TRACK);
  }
  const struct tcxo_stats* t = tcxo_get_stats();
  printf("tcxo err %d ppt (want 1500000), resid %d, xtal %d ppt\n", t->err_ppt, t->resid_ppt, t->xtal_ppt);
  assert(t->ratio_valid && t->hold_ok && t->from == TCXO_FROM_TRACK && t->bad_spacing == 0);
  assert(abs(t->err_ppt - 1500000) < 3000);
  assert(llabs(tcxo_hold_rate_q16() - fit_q16) < PPB_Q16); /* 100 s into holdover */
  assert(tcxo_get_table()->global_n == 180);
  /* a different frequency is refused, not mistaken for one */
  uint32_t c = 777;
  for (int i = 0; i < 10; i++) {
    edges += TCXO_EVENT_CYCLES;
    tcxo_event(edges, c);
    c += (uint32_t)(1246117ull * TICK_HZ / 80000000);
  }
  assert(tcxo_get_stats()->bad_spacing > 0 && !tcxo_get_stats()->ratio_valid);
  /* and the rate it had is kept through the gap */
  tcxo_second(0, 1, 100);
  assert(tcxo_get_stats()->hold_ok && llabs(tcxo_hold_rate_q16() - fit_q16) < PPB_Q16);
}

/* A DS3231 and a crystal over a temperature that falls and rises. The chip
 * converts every 64 s and retunes when its quarter-degree reading changes;
 * between retunes its error follows the true temperature. */
struct saw {
  long double ev, now, err_ns, worst_ppb;
  int reg, sec, glitch;
  uint32_t edges;
};

static void saw_run(struct saw* w, int seconds, long double t_start, long double slope, int locked) {
  for (int i = 0; i < seconds; i++, w->sec++) {
    long double temp = t_start + slope * i;
    if (w->sec % 64 == 0) w->reg = (int)lroundl(temp * 4);
    long double base = 245e-9L + 12e-9L * ((w->reg % 3) - 1);
    long double et = base + 0.6e-6L * (temp - w->reg / 4.0L);          /* 150 ppb a quarter degree */
    long double rate = TICK_HZ * (1.0L - 20.76e-6L - 0.2e-6L * (temp - 6.0L)); /* k = 0.25 */
    long double period = 256.0L / (32768.0L * (1.0L + et)) * rate;
    w->now += rate;
    for (; w->ev < w->now; w->ev += period) {
      w->edges += TCXO_EVENT_CYCLES;
      tcxo_event(w->edges, (uint32_t)(uint64_t)floorl(w->ev));
    }
    /* a snapshot stamped 2.5 ms early */
    if (w->glitch && i % 700 == 350)
      tcxo_event(w->edges + TCXO_EVENT_CYCLES, (uint32_t)(uint64_t)floorl(w->ev) - TICK_HZ / 400);
    if (w->glitch && i % 70 == 35) w->ev -= period / 256; /* a stray edge: every capture after it a cycle early */
    tcxo_second(locked ? (int64_t)(rate * 65536.0L) : 0, 1, w->reg);
    if (!locked) {
      assert(tcxo_get_stats()->hold_ok && tcxo_hold_rate_q16());
      long double ppb = ((long double)tcxo_hold_rate_q16() / 65536.0L - rate) / rate * 1e9L;
      w->err_ns += ppb;
      if (fabsl(ppb) > w->worst_ppb) w->worst_ppb = fabsl(ppb);
    }
  }
}

static void test_tcxo_sawtooth(void) {
  struct tcxo_table* tb = tcxo_get_table();
  memset(tb, 0, sizeof *tb);
  tcxo_init();
  struct saw w = {.ev = 999.0L};
  const long double sl = 0.0002L;
  /* locked: 6.6 C down to 5.4 C and back, twice */
  for (int lap = 0; lap < 2; lap++) {
    saw_run(&w, 6000, 6.6L, -sl, 1);
    saw_run(&w, 6000, 5.4L, +sl, 1);
  }
  const struct tcxo_stats* t = tcxo_get_stats();
  printf("tcxo sawtooth: at 6.0 C edges %d and %d ppb (want 308, 158), k %d ppm (want 250000), step err %d ppt, track err %d ppt\n",
         tb->hi[184] * TCXO_EDGE_PPT / 1000, tb->lo[184] * TCXO_EDGE_PPT / 1000, t->k_ppm, t->step_err_ppt, t->track_err_ppt);
  assert(tb->hi_n[184] >= 2 && tb->lo_n[184] >= 2);
  assert(abs(tb->hi[184] * TCXO_EDGE_PPT - 308000) < 10000 && abs(tb->lo[184] * TCXO_EDGE_PPT - 158000) < 10000);
  assert(abs(t->k_ppm - 250000) < 30000);
  assert(t->step_err_ppt < 20000 && t->track_err_ppt < 10000);
  /* holdover over the same ground, with the 32 kHz glitching now and then */
  w.glitch = 1;
  saw_run(&w, 6000, 6.6L, -sl, 0);
  saw_run(&w, 6000, 5.4L, +sl, 0);
  printf("  3.3 h holdover through 10 retunes: %.1f us, worst rate error %.1f ppb, %u slips, %u bad spacings\n",
         (double)(w.err_ns / 1000), (double)w.worst_ppb, t->slips, t->bad_spacing);
  assert(t->from == TCXO_FROM_EDGE && t->bad_spacing >= 10 && t->bad_spacing < 30 && t->slips >= 150);
  assert(fabsl(w.err_ns) < 60000 && w.worst_ppb < 25);
  /* colder than ever learned: carried through the retunes, and said so */
  w.err_ns = w.worst_ppb = 0;
  saw_run(&w, 6000, 6.6L, -sl, 1);
  saw_run(&w, 5000, 5.4L, -sl, 0);
  printf("  1.4 h holdover into 4 unlearned retunes: %.1f us, worst rate error %.1f ppb\n",
         (double)(w.err_ns / 1000), (double)w.worst_ppb);
  assert(t->from == TCXO_FROM_FREE && w.worst_ppb < 150);
}

/* Snapshots at TCXO +1.5 ppm against a crystal 20 ppm slow, GPS-locked. */
struct snap {
  long double ev, now, rate, period;
  uint32_t edges;
};

static void snap_init(struct snap* s, uint32_t edges) {
  s->ev = 4321.0L;
  s->now = 0;
  s->rate = TICK_HZ * (1.0L - 20e-6L);
  s->period = 256.0L / (32768.0L * (1.0L + 1.5e-6L)) * s->rate;
  s->edges = edges;
}

/* One second; every snapshot is read twice, as a polling loop does. */
static void snap_second(struct snap* s, int skip_from, int skip_n) {
  s->now += s->rate;
  for (int i = 0; s->ev < s->now; s->ev += s->period, i++) {
    s->edges += TCXO_EVENT_CYCLES;
    if (i >= skip_from && i < skip_from + skip_n) continue;
    tcxo_event(s->edges, (uint32_t)(uint64_t)floorl(s->ev));
    tcxo_event(s->edges, (uint32_t)(uint64_t)floorl(s->ev));
  }
  tcxo_second((int64_t)(s->rate * 65536.0L), 1, 100);
}

static void test_tcxo_snapshots(void) {
  struct snap s;
  const struct tcxo_stats* t = tcxo_get_stats();
  /* PRU0's edge count wraps; a snapshot read again changes nothing */
  memset(tcxo_get_table(), 0, sizeof(struct tcxo_table));
  tcxo_init();
  uint32_t bad = t->bad_spacing, slips = t->slips;
  snap_init(&s, 0u - 40 * TCXO_EVENT_CYCLES);
  for (int i = 0; i < 40; i++) snap_second(&s, 0, 0);
  assert(t->ratio_valid && t->bad_spacing == bad && t->slips == slips);
  assert(abs(t->err_ppt - 1500000) < 3000);
  /* a second away from the loop: the count says how many snapshots went by */
  snap_second(&s, 0, 128);
  snap_second(&s, 0, 0);
  assert(t->ratio_valid && t->bad_spacing == bad);
  assert(abs(t->err_ppt - 1500000) < 3000);
  /* away past the capture counter's reach: started over, then back */
  for (int i = 0; i < 11; i++) snap_second(&s, 0, 200);
  assert(t->bad_spacing == bad);
  snap_second(&s, 0, 0);
  assert(t->bad_spacing == bad + 1 && !t->ratio_valid);
  for (int i = 0; i < 20; i++) snap_second(&s, 0, 0);
  assert(t->ratio_valid && t->bad_spacing == bad + 1 && abs(t->err_ppt - 1500000) < 3000);
  /* PRU0 restarted: its count starts again from zero */
  s.edges = 0;
  snap_second(&s, 0, 0);
  assert(t->bad_spacing == bad + 2);
  for (int i = 0; i < 20; i++) snap_second(&s, 0, 0);
  assert(t->ratio_valid && t->bad_spacing == bad + 2 && abs(t->err_ppt - 1500000) < 3000);
  /* a count that is not a whole snapshot is not believed */
  s.edges += 1;
  snap_second(&s, 0, 0);
  assert(t->bad_spacing == bad + 3);
  /* an edge PRU0 rejected as a glitch: every capture after it a cycle late */
  for (int i = 0; i < 20; i++) snap_second(&s, 0, 0);
  s.ev += s.period / 256;
  snap_second(&s, 0, 0);
  assert(t->slips == slips + 1 && t->bad_spacing == bad + 3);
  for (int i = 0; i < 20; i++) snap_second(&s, 0, 0);
  assert(t->ratio_valid && abs(t->err_ppt - 1500000) < 3000);
  printf("tcxo snapshots: %u bad spacings, %u slip, err %d ppt\n", t->bad_spacing - bad, t->slips - slips,
         t->err_ppt);
}

int main(void) {
  setvbuf(stdout, NULL, _IONBF, 0);
  test_tcxo();
  test_tcxo_sawtooth();
  test_tcxo_snapshots();
  puts("tcxo tests passed");
  return 0;
}
