// SPDX-License-Identifier: MIT-0
// Host tests for the parts taken from esp32-ntp: the clock fit, the NMEA
// reader and the NTP packet code. make test
#include "clock.h"
#include "config.h"
#include "div.h"
#include "nmea.h"
#include "ntp.h"
#include "proto.h"
#include "ptp.h"
#include "txg.h"
#include "ubx.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint64_t rng = 88172645463325252ull;
static uint32_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return (uint32_t)(rng >> 16); }

static void test_math(void) {
  for (int i = 0; i < 100000; i++) {
    uint64_t a = ((uint64_t)rnd() << 32) | rnd(), b = ((uint64_t)rnd() << 32) | rnd();
    assert(clk_mulhi64(a, b) == (uint64_t)(((unsigned __int128)a * b) >> 64));
    uint64_t d = ((uint64_t)TICK_HZ << 16) + (int32_t)rnd() / 8;
    assert(clk_div_2p96(d) == (uint64_t)((((unsigned __int128)1) << 96) / d));
  }
}

/* A crystal `ppm` off nominal, pulses with `jit` ticks of noise either way. */
static double run_clock(double ppm, int jit, double drift_ppm_per_s, int secs) {
  clk_init();
  long double rate = TICK_HZ * (1.0L + ppm * 1e-6L);
  long double tick = 123456789.0L; /* true tick position of pulse 0 */
  uint32_t sec0 = 3900000000u;
  long double last_true = 0;
  long double last_rate = rate;
  for (int k = 0; k < secs; k++) {
    long double t = tick;
    int j = jit ? (int)(rnd() % (2 * jit + 1)) - jit : 0;
    uint32_t cap = (uint32_t)(uint64_t)floorl(t + j);
    clk_pulse(cap, 0, 1, sec0 + k);
    last_true = t;
    last_rate = rate;
    tick += rate;
    rate += TICK_HZ * drift_ppm_per_s * 1e-6L;
  }
  assert(clk_valid());
  double worst = 0;
  for (int i = 0; i < 2000; i++) {
    long double off = (long double)(rnd() % TICK_HZ) + 0.37L;
    uint32_t cap = (uint32_t)(uint64_t)floorl(last_true + off);
    long double frac_tick = (last_true + off) - floorl(last_true + off);
    uint32_t s, f;
    assert(clk_ntp(cap, (int32_t)(frac_tick * 65536), &s, &f));
    long double got = (long double)(s - (sec0 + secs - 1)) + f / 4294967296.0L;
    long double want = off / last_rate;
    double e = fabs((double)((got - want) * 1e9L));
    if (e > worst) worst = e;
  }
  return worst;
}

static void test_clock(void) {
  /* no noise, steady rate: the arithmetic alone */
  double e = run_clock(-20.85, 0, 0, 60);
  printf("clock exact: worst %.3f ns\n", e);
  assert(e < 0.3); /* one unit of the NTP fraction is 0.233 ns */
  e = run_clock(+35.1, 0, 0, 60);
  assert(e < 0.3);
  /* 25 ns of pulse noise, 60 s */
  e = run_clock(-20.85, 2, 0, 90);
  printf("clock noisy: worst %.1f ns\n", e);
  assert(e < 30.0);
  const struct clk_stats* st = clk_get_stats();
  assert(st->count == FIT_N && st->valid);

  /* a missing pulse keeps the count right */
  clk_init();
  uint32_t rate = TICK_HZ - 4170, cap = 1000, sec = 3900000000u;
  for (int k = 0; k < 20; k++) {
    if (k != 10) clk_pulse(cap, 0, 1, sec);
    cap += rate; sec++;
  }
  assert(clk_valid() && clk_last_sec() == sec - 1);
  /* a spurious edge mid-second is ignored */
  clk_pulse(cap - rate / 2, 0, 0, 0);
  clk_pulse(cap, 0, 1, sec);
  assert(clk_last_sec() == sec);
  /* a pulse 10 us out is rejected, the next good one accepted */
  cap += rate; sec++;
  clk_pulse(cap + 2000, 0, 1, sec);
  assert(clk_last_sec() == sec - 1);
  cap += rate; sec++;
  clk_pulse(cap, 0, 1, sec);
  assert(clk_last_sec() == sec);
  /* one wrong sentence does not move the count; three do */
  cap += rate; sec++;
  clk_pulse(cap, 0, 1, sec + 7);
  assert(clk_last_sec() == sec);
  for (int k = 0; k < 3; k++) { cap += rate; sec++; clk_pulse(cap, 0, 1, sec + 5); }
  assert(clk_get_stats()->count == 1);
  for (int k = 0; k < 10; k++) { cap += rate; sec++; clk_pulse(cap, 0, 1, sec + 5); }
  assert(clk_valid() && clk_last_sec() == sec + 5);
  /* no sentences at all: nothing is served */
  clk_init();
  for (int k = 0; k < 20; k++) { clk_pulse(cap, 0, 0, 0); cap += rate; }
  assert(!clk_valid());
  /* the tick counter wrapping mid-fit changes nothing */
  clk_init();
  cap = 0xFFFFFFFFu - 5 * rate;
  for (int k = 0; k < 20; k++) { clk_pulse(cap, 0, 1, sec + k); cap += rate; }
  uint32_t s, f;
  assert(clk_ntp(cap - rate + rate / 2, 0, &s, &f));
  assert(s == sec + 19 && f > 0x7FFFF000u && f < 0x80001000u);
}

static long double true_ns(long double tick, long double t0, long double rate, uint32_t sec0) {
  (void)sec0;
  return (tick - t0) / rate * 1e9L;
}

static double model_err_ns(long double tick, long double t0, long double rate, uint32_t sec0) {
  uint32_t s, f;
  assert(clk_ntp((uint32_t)(uint64_t)floorl(tick), (int32_t)((tick - floorl(tick)) * 65536), &s, &f));
  long double got = ((long double)(int32_t)(s - sec0) + f / 4294967296.0L) * 1e9L;
  return (double)(got - true_ns(tick, t0, rate, sec0));
}

static void test_coast(void) {
  clk_init();
  long double rate = TICK_HZ * (1.0L - 20.85e-6L), t0 = 5000000.0L, tick = t0;
  int64_t rate_q16 = (int64_t)(rate * 65536.0L);
  uint32_t sec0 = 3900000000u;
  int k = 0;
  for (; k < 60; k++, tick += rate) {
    clk_pulse((uint32_t)(uint64_t)floorl(tick), 0, 1, sec0 + k);
    clk_second((uint32_t)(uint64_t)(tick + rate * 0.3L), rate_q16);
  }
  assert(clk_valid() && clk_fit_full() && !clk_coasting());
  /* pulses stop: an hour on a perfect holdover rate stays within the fit's error */
  for (int i = 0; i < 3600; i++, k++, tick += rate)
    clk_second((uint32_t)(uint64_t)(tick + rate * 0.3L), rate_q16);
  assert(clk_valid() && clk_coasting() && clk_coast_s() >= 3599 && clk_coast_s() <= 3601);
  double e = model_err_ns(tick + rate * 0.41L, t0, rate, sec0);
  printf("coast 1 h on a true rate: %.2f ns\n", e);
  assert(fabs(e) < 2.0);
  /* a holdover rate 0.1 ppm off moves it 100 ns a second */
  for (int i = 0; i < 100; i++, k++, tick += rate)
    clk_second((uint32_t)(uint64_t)(tick + rate * 0.3L), rate_q16 + (int64_t)(0.1e-6 * TICK_HZ * 65536));
  double e2 = model_err_ns(tick + rate * 0.41L, t0, rate, sec0);
  printf("then 100 s at +0.1 ppm: %.1f ns\n", e2 - e);
  assert(fabs(fabs(e2 - e) - 10000.0) < 250.0);
  /* pulses return: the fit takes over again and the error is gone */
  for (int i = 0; i < 12; i++, k++, tick += rate) {
    clk_pulse((uint32_t)(uint64_t)floorl(tick), 0, 1, sec0 + k);
    clk_second((uint32_t)(uint64_t)(tick + rate * 0.3L), rate_q16);
  }
  assert(clk_valid() && !clk_coasting() && clk_coast_s() == 0);
  e = model_err_ns(tick - rate * 0.5L, t0, rate, sec0);
  assert(fabs(e) < 1.0);
  /* a single missing pulse does not disturb served time */
  tick += rate; k++;
  clk_second((uint32_t)(uint64_t)(tick + rate * 0.3L), rate_q16);
  e = model_err_ns(tick + rate * 0.35L, t0, rate, sec0);
  assert(fabs(e) < 1.0);
  clk_unlock();
  assert(!clk_valid());
}


/* A crystal whose rate moves: tick position of pulse k, exact. */
static long double bent(long double t0, long double rate, long double acc, long double k) {
  return t0 + rate * k + acc * k * k / 2;
}

/* The same curve by least squares in long double: value and slope at the newest point. */
static void ref_fit(const long double* x, const long double* y, int n, long double* b, long double* slope) {
  long double m[3][4] = {{0}};
  for (int i = 0; i < n; i++) {
    long double p[3] = {1, x[i], x[i] * x[i]};
    for (int r = 0; r < 3; r++) {
      for (int c = 0; c < 3; c++) m[r][c] += p[r] * p[c];
      m[r][3] += p[r] * y[i];
    }
  }
  for (int c = 0; c < 3; c++)
    for (int r = 0; r < 3; r++) {
      if (r == c) continue;
      long double f = m[r][c] / m[c][c];
      for (int j = 0; j < 4; j++) m[r][j] -= f * m[c][j];
    }
  *b = m[0][3] / m[0][0];
  *slope = m[1][3] / m[1][1];
}

static void test_bend(void) {
  for (int i = 0; i < 100000; i++) {
    int64_t a = (int64_t)(((uint64_t)rnd() << 32) | rnd()) >> (rnd() % 40);
    int64_t b = (int64_t)(((uint64_t)rnd() << 32) | rnd()) >> (rnd() % 40);
    int64_t d = (int64_t)((((uint64_t)rnd() << 32) | rnd()) >> (1 + rnd() % 40)) + 1;
    __int128 q = (__int128)a * b / d;
    int64_t got = clk_muldiv(a, b, d);
    if (q > -((__int128)1 << 62) && q < ((__int128)1 << 62)) assert(got == (int64_t)q);
  }
  /* the rate moves 5.6 parts in 1e9 each second: a line through 32 s would trail by 478 ns */
  long double rate = TICK_HZ * (1.0L - 20.85e-6L), acc = -5.6e-9L * TICK_HZ, t0 = 7654321.25L;
  uint32_t sec0 = 3900000000u;
  clk_init();
  int k = 0;
  for (; k < 90; k++) {
    long double t = bent(t0, rate, acc, k);
    clk_pulse((uint32_t)(uint64_t)floorl(t), (int32_t)((t - floorl(t)) * 65536), 1, sec0 + k);
  }
  assert(clk_fit_full());
  double worst = 0;
  for (int i = 0; i <= 100; i++) {
    long double at = k - 1 + i / 100.0L, t = bent(t0, rate, acc, at);
    uint32_t s, f;
    assert(clk_ntp((uint32_t)(uint64_t)floorl(t), (int32_t)((t - floorl(t)) * 65536), &s, &f));
    long double got = (long double)(int32_t)(s - sec0) + f / 4294967296.0L;
    double e = fabs((double)((got - at) * 1e9L));
    if (e > worst) worst = e;
  }
  printf("moving rate: worst %.2f ns, drift %.4f of %.4f ticks/s2\n", worst,
         clk_get_stats()->drift_q16 / 65536.0, (double)acc);
  assert(worst < 3.3); /* the second after the pulse runs on the tangent: half the drift, 2.8 ns */
  assert(fabs(clk_get_stats()->drift_q16 / 65536.0 - (double)acc) < 0.001);
  assert(clk_get_stats()->resid_rms_q8 < 2);

  /* noise, missing pulses and corrections: the integer fit against the long double one */
  double worst_ref = 0;
  for (int round = 0; round < 300; round++) {
    clk_init();
    long double hx[FIT_N], hy[FIT_N], x[FIT_N], y[FIT_N];
    int have = 0, last = 0;
    acc = ((int)(rnd() % 2001) - 1000) * 1e-12L * TICK_HZ;
    int len = 40 + (int)(rnd() % 60);
    uint32_t cap0 = 0;
    for (k = 0; k < len; k++) {
      if (k > 2 && rnd() % 9 == 0) continue;
      long double t = bent(t0, rate, acc, k) + (int)(rnd() % 9) - 4;
      int32_t corr = (int32_t)(rnd() % 400000) - 200000;
      uint32_t cap = (uint32_t)(uint64_t)floorl(t);
      uint32_t before = clk_get_stats()->pulses;
      clk_pulse(cap, corr, 1, sec0 + k);
      if (clk_get_stats()->pulses == before) continue;
      if (have == FIT_N) { memmove(hx, hx + 1, sizeof hx - sizeof hx[0]); memmove(hy, hy + 1, sizeof hy - sizeof hy[0]); have--; }
      hx[have] = k;
      hy[have] = floorl(t) + corr / 65536.0L;
      have++;
      last = k;
      cap0 = cap;
    }
    assert(have >= CLK_BEND_MIN && clk_get_stats()->count == have);
    for (int i = 0; i < have; i++) { x[i] = hx[i] - last; y[i] = hy[i] - (long double)cap0 - x[i] * TICK_HZ; }
    long double b, slope;
    ref_fit(x, y, have, &b, &slope);
    /* the tick the model puts at second `last`, and half a second on */
    for (int half = 0; half < 2; half++) {
      long double tick = (long double)cap0 + b + half * (TICK_HZ + slope) / 2;
      uint32_t s, f;
      assert(clk_ntp((uint32_t)(uint64_t)floorl(tick), (int32_t)((tick - floorl(tick)) * 65536), &s, &f));
      long double got = (long double)(int32_t)(s - (sec0 + last)) + f / 4294967296.0L;
      double e = fabs((double)((got - half * 0.5L) * 1e9L));
      if (e > worst_ref) worst_ref = e;
    }
  }
  printf("against the long double fit: worst %.3f ns\n", worst_ref);
  assert(worst_ref < 0.5); /* one unit of the NTP fraction is 0.233 ns */
}

static void test_civil(void) {
  int y, mo, d, h, mi, sc, wd;
  uint32_t t = civil_to_ntp(2026, 12, 4, 3, 21, 9);
  ntp_to_civil(t, &y, &mo, &d, &h, &mi, &sc, &wd);
  assert(y == 2026 && mo == 12 && d == 4 && h == 3 && mi == 21 && sc == 9 && wd == 5);
  ntp_to_civil(civil_to_ntp(2028, 2, 29, 23, 59, 59), &y, &mo, &d, &h, &mi, &sc, &wd);
  assert(y == 2028 && mo == 2 && d == 29 && wd == 2);
}

static void test_nmea(void) {
  const char* s = "$GNRMC,123519.00,A,4807.038,N,01131.000,E,022.4,084.4,230394,003.1,W*";
  uint8_t x = 0;
  for (const char* p = s + 1; *p != '*'; p++) x ^= (uint8_t)*p;
  char buf[128];
  snprintf(buf, sizeof buf, "%s%02X\r\n", s, x);
  uint32_t sec = 0;
  int got = 0;
  for (char* p = buf; *p; p++) got |= nmea_feed(*p, &sec);
  assert(got);
  /* 1994-03-23 12:35:19 UTC */
  assert(sec == 764426119u + 2208988800u);
  /* bad checksum, and status V, are refused */
  buf[10] ^= 1;
  got = 0;
  for (char* p = buf; *p; p++) got |= nmea_feed(*p, &sec);
  assert(!got);
  const char* v = "$GPRMC,123519.00,V,,,,,,,230394,,*";
  x = 0;
  for (const char* p = v + 1; *p != '*'; p++) x ^= (uint8_t)*p;
  snprintf(buf, sizeof buf, "%s%02X\r\n", v, x);
  got = 0;
  for (char* p = buf; *p; p++) got |= nmea_feed(*p, &sec);
  assert(!got);
}


static void test_ntp(void) {
  const uint8_t pip[4] = {192, 168, 1, 24};
  uint8_t req[48] = {0x23};
  for (int i = 40; i < 48; i++) req[i] = (uint8_t)(0xA0 + i);
  assert(ntp_request_ok(req, 48) && !ntp_request_ok(req, 47));
  assert(ntp_frame_ns(48, 0, 100) == 7520 && ntp_frame_ns(48, 0, 10) == 75200);
  assert(ntp_frame_ns(48, 1, 100) == 7840);
  /* first exchange is basic */
  struct ntp_peer* p = ntp_peer_for(pip);
  uint8_t rsp[48];
  assert(ntp_reply(rsp, req, p, 1, 1000, 0x1111, 999, 1) == 0);
  assert(memcmp(rsp + 24, req + 40, 8) == 0);
  assert((rsp[0] >> 6) == 0 && rsp[1] == 1 && (rsp[0] & 7) == 4);
  put32(rsp + 40, 1000); put32(rsp + 44, 0x2222);
  ntp_sent(p, rsp, 1000, 0x3333);
  /* client echoes our receive stamp: interleaved, carrying the measured stamp */
  uint8_t req2[48] = {0x23};
  memcpy(req2 + 24, rsp + 32, 8);
  for (int i = 32; i < 40; i++) req2[i] = (uint8_t)i;
  for (int i = 40; i < 48; i++) req2[i] = (uint8_t)(i * 3);
  uint8_t rsp2[48];
  assert(ntp_reply(rsp2, req2, p, 1, 1001, 0x4444, 1000, 1) == 1);
  assert(memcmp(rsp2 + 24, req2 + 32, 8) == 0);
  uint8_t want[8];
  put32(want, 1000); put32(want + 4, 0x3333);
  assert(memcmp(rsp2 + 40, want, 8) == 0);
  /* a stale origin falls back to basic */
  req2[24] ^= 1;
  assert(ntp_reply(rsp2, req2, p, 1, 1001, 0x4444, 1000, 1) == 0);
  /* unlocked: alarm bits, never interleaved */
  req2[24] ^= 1;
  assert(ntp_reply(rsp2, req2, p, 0, 0, 0, 0, 65536) == 0 && (rsp2[0] >> 6) == 3);
  assert(rsp[3] == 0xE4);
}

static void test_div(void) {
  for (int i = 0; i < 2000000; i++) {
    uint64_t n = (((uint64_t)rnd() << 32) | rnd()) >> (rnd() & 63);
    uint64_t d = (((uint64_t)rnd() << 32) | rnd()) >> (rnd() & 63);
    uint64_t r;
    if (d) {
      assert(div_u64(n, d, &r) == n / d && r == n % d);
      int64_t sn = (int64_t)n, sd = (int64_t)d, sr;
      if (i & 1) sn = -sn;
      if (i & 2) sd = -sd;
      if (!(sn == INT64_MIN && sd == -1)) assert(div_s64(sn, sd, &sr) == sn / sd && sr == sn % sd);
    }
    uint32_t n32 = (uint32_t)n, d32 = (uint32_t)d, r32;
    if (d32) {
      assert(div_u32(n32, d32, &r32) == n32 / d32 && r32 == n32 % d32);
      int32_t a = (int32_t)n32, b = (int32_t)d32, sr32;
      if (!(a == INT32_MIN && b == -1)) assert(div_s32(a, b, &sr32) == a / b && sr32 == a % b);
    }
  }
  uint64_t r;
  uint32_t r32;
  assert(div_u64(~0ull, 1, &r) == ~0ull && r == 0);
  assert(div_u64(5, 0, &r) == 0 && r == 5); /* by zero: defined, not trapped */
  assert(div_u32(5, 0, &r32) == 0 && r32 == 5);
}

static void test_ptp(void) {
  static const uint8_t m[6] = {0x02, 0x11, 0x22, 0x33, 0x44, 0x55};
  static const uint8_t id[10] = {0x02, 0x11, 0x22, 0xFF, 0xFE, 0x33, 0x44, 0x55, 0, 1};
  struct ptp_port p;
  struct ptp_time t;
  uint8_t b[PTP_ANNOUNCE_LEN], r[PTP_DELAY_RESP_LEN];
  ptp_port_init(&p, m, 7);
  assert(memcmp(p.id, id, 10) == 0 && p.domain == 7);

  ptp_from_ntp(3900000000u, 0x80000000u, 37, &t);
  assert(t.sec == 1691011237u && t.ns == 500000000 && t.sub == 0);
  ptp_from_ntp(100, 1, 37, &t); /* era 1, and a quarter of a nanosecond */
  assert(t.sec == 100 + 4294967296ull - 2208988800u + 37 && t.ns == 0 && t.sub == 15258);

  assert(ptp_sync(b, &p, 0x1234) == 44);
  assert(b[0] == 0 && b[1] == 2 && b[2] == 0 && b[3] == 44 && b[4] == 7 && b[6] == 0x02 && b[7] == 0);
  assert(memcmp(b + 20, id, 10) == 0 && b[30] == 0x12 && b[31] == 0x34 && b[32] == 0 && b[33] == 0);

  t.sec = 0x0102030405ull; t.ns = 0x3B9AC9FF; t.sub = 0xABCD;
  assert(ptp_follow_up(b, &p, 0x1234, &t) == 44);
  static const uint8_t ts[10] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x3B, 0x9A, 0xC9, 0xFF};
  assert(b[0] == 8 && b[6] == 0 && b[32] == 2 && memcmp(b + 34, ts, 10) == 0);
  assert(b[13] == 0 && b[14] == 0xAB && b[15] == 0xCD && b[30] == 0x12 && b[31] == 0x34);

  struct ptp_quality q = {6, 0x21, 0x20, 1, 37};
  assert(ptp_announce(b, &p, 9, &q) == 64);
  assert(b[0] == 0x0B && b[3] == 64 && b[7] == 0x3C && b[32] == 5 && b[33] == 1);
  assert(b[44] == 0 && b[45] == 37 && b[47] == 128 && b[48] == 6 && b[49] == 0x21 && b[52] == 128);
  assert(memcmp(b + 53, id, 8) == 0 && b[61] == 0 && b[62] == 0 && b[63] == 0x20);
  q.traceable = 0;
  ptp_announce(b, &p, 9, &q);
  assert(b[7] == 0x0C);

  /* a Delay_Req from another clock, with a correction a switch put in */
  uint8_t req[44];
  memset(req, 0, sizeof req);
  req[0] = 0x01; req[1] = 0x12; req[3] = 44; req[4] = 7; req[15] = 0x99;
  for (int i = 0; i < 10; i++) req[20 + i] = (uint8_t)(0xA0 + i);
  req[30] = 0xBE; req[31] = 0xEF;
  assert(ptp_delay_req_ok(req, 44, &p) && !ptp_delay_req_ok(req, 43, &p));
  req[4] = 8; assert(!ptp_delay_req_ok(req, 44, &p)); req[4] = 7;
  req[0] = 0x00; assert(!ptp_delay_req_ok(req, 44, &p)); req[0] = 0x01;
  assert(ptp_delay_resp(r, &p, req, &t, 1) == 54);
  assert(r[0] == 9 && r[3] == 54 && r[6] == 0x04 && r[15] == 0x99 && r[30] == 0xBE && r[31] == 0xEF);
  assert(r[32] == 3 && memcmp(r + 34, ts, 10) == 0 && memcmp(r + 44, req + 20, 10) == 0);
  assert(memcmp(r + 20, id, 10) == 0);
  ptp_delay_resp(r, &p, req, &t, 0);
  assert(r[6] == 0);

  assert(ptp_accuracy(25) == 0x20 && ptp_accuracy(26) == 0x21 && ptp_accuracy(1000) == 0x23);
  assert(ptp_accuracy(10000000) == 0x2B && ptp_accuracy(20000000000ll) == 0x31);

  /* the group frame: one hop, checksums good */
  static const uint8_t ip4[4] = {192, 168, 1, 123};
  uint8_t f[128];
  int n = ptp_sync(b, &p, 1);
  int len = build_udp(f, m, ip4, ptp_group_mac, ptp_group_ip, 319, 319, b, n);
  ip_set_ttl(f, 1);
  udp_finish(f);
  assert(len == 86 && f[ETH_HDR + 8] == 1 && csum16(f + ETH_HDR, 20, 0) == 0xFFFF);
}


static int ubx_msg(uint8_t* out, uint8_t cls, uint8_t id, const uint8_t* payload, int n) {
  out[0] = 0xB5; out[1] = 0x62; out[2] = cls; out[3] = id;
  out[4] = (uint8_t)n; out[5] = (uint8_t)(n >> 8);
  if (n) memcpy(out + 6, payload, (size_t)n);
  uint8_t a = 0, b = 0;
  for (int i = 2; i < 6 + n; i++) { a = (uint8_t)(a + out[i]); b = (uint8_t)(b + a); }
  out[6 + n] = a; out[7 + n] = b;
  return 8 + n;
}

static int ubx_run(const uint8_t* m, int n, uint32_t* sec) {
  int got = 0;
  for (int i = 0; i < n; i++) got += ubx_feed(m[i], sec);
  return got;
}

static void test_ubx(void) {
  uint8_t pvt[92] = {0}, m[600];
  uint32_t sec = 0;
  pvt[4] = 2026 & 0xFF; pvt[5] = 2026 >> 8; pvt[6] = 12; pvt[7] = 4;
  pvt[8] = 18; pvt[9] = 30; pvt[10] = 59;
  pvt[11] = 0x07; pvt[20] = 3; pvt[21] = 0x01; pvt[23] = 11;
  int n = ubx_msg(m, 0x01, 0x07, pvt, 92);
  assert(ubx_run(m, n, &sec) == 1 && sec == civil_to_ntp(2026, 12, 4, 18, 30, 59));
  assert(ubx_fix == 3 && ubx_sats == 11);
  /* the request for it is a well-formed message */
  static const uint8_t want[3] = {0x01, 0x07, 0x01};
  uint8_t w[16];
  assert(ubx_msg(w, 0x06, 0x01, want, 3) == UBX_WANT_PVT_LEN && memcmp(w, ubx_want_pvt, UBX_WANT_PVT_LEN) == 0);
  /* a damaged byte */
  m[20] ^= 4;
  assert(ubx_run(m, n, &sec) == 0);
  m[20] ^= 4;
  /* the edge of the pulse to come: time of week, error in ps, flags */
  uint8_t tp[16] = {0};
  uint32_t tow = 412345000u, before = ubx_tp_n;
  int32_t q = -8317;
  memcpy(tp, &tow, 4); memcpy(tp + 8, &q, 4); tp[14] = 0x09;
  pvt[0] = 0x28; pvt[1] = 0xE0; pvt[2] = 0x93; pvt[3] = 0x18; /* 412344360 */
  n = ubx_msg(m, 0x01, 0x07, pvt, 92);
  n += ubx_msg(m + n, 0x0D, 0x01, tp, 16);
  assert(ubx_run(m, n, &sec) == 1 && ubx_itow_ms == 412344360u);
  assert(ubx_tp_n == before + 1 && ubx_tp_tow_ms == tow && ubx_tp_qerr_ps == q && ubx_tp_flags == 0x09);
  m[n - 3] ^= 1;
  ubx_run(m, n, &sec);
  assert(ubx_tp_n == before + 1);
  static const uint8_t want_tp[3] = {0x0D, 0x01, 0x01};
  assert(ubx_msg(w, 0x06, 0x01, want_tp, 3) == UBX_WANT_TP_LEN && memcmp(w, ubx_want_tp, UBX_WANT_TP_LEN) == 0);
  memset(pvt, 0, 4);
  n = ubx_msg(m, 0x01, 0x07, pvt, 92);
  /* other messages before and after, one of them long, and noise with sync bytes in it */
  uint8_t other[300];
  for (int i = 0; i < 300; i++) other[i] = (uint8_t)(i * 7 + 0xB5);
  int k = ubx_msg(m, 0x01, 0x35, other, 300);
  m[k++] = 0xB5; m[k++] = 0xB5;
  k += ubx_msg(m + k, 0x01, 0x07, pvt, 92);
  k += ubx_msg(m + k, 0x01, 0x04, other, 18);
  sec = 0;
  assert(ubx_run(m, k, &sec) == 1 && sec == civil_to_ntp(2026, 12, 4, 18, 30, 59));
  /* time not fully resolved, then no fix */
  pvt[11] = 0x03;
  n = ubx_msg(m, 0x01, 0x07, pvt, 92);
  assert(ubx_run(m, n, &sec) == 0);
  pvt[11] = 0x07; pvt[21] = 0;
  n = ubx_msg(m, 0x01, 0x07, pvt, 92);
  assert(ubx_run(m, n, &sec) == 0);
  /* a leap second */
  pvt[21] = 1; pvt[8] = 23; pvt[9] = 59; pvt[10] = 60;
  n = ubx_msg(m, 0x01, 0x07, pvt, 92);
  assert(ubx_run(m, n, &sec) == 1 && sec == civil_to_ntp(2026, 12, 4, 23, 59, 59) + 1);
  /* cut off mid-message, then a whole one */
  pvt[10] = 1;
  n = ubx_msg(m, 0x01, 0x07, pvt, 92);
  assert(ubx_run(m, 40, &sec) == 0);
  ubx_run(m, n, &sec); /* swallowed as the rest of the first */
  assert(ubx_run(m, n, &sec) == 1 && sec == civil_to_ntp(2026, 12, 4, 23, 59, 1));
  /* random bytes never report a time */
  for (int i = 0; i < 2000000; i++) assert(!ubx_feed((uint8_t)rnd(), &sec));
}

/* The MAC as measured: ready lmin after the write, start at the next point of
 * a grid that drifts against our ticks. All in ns from an arbitrary origin. */
static long double sim_grid0, sim_rate; /* a grid point, and drift in ns per ns */
static int32_t sim_start(long double write_ns, int32_t lmin, int jitter) {
  long double ready = write_ns + lmin + (jitter ? (int)(rnd() % (2 * jitter + 1)) - jitter : 0);
  long double g0 = sim_grid0 + sim_rate * ready;
  long double k = ceill((ready - g0) / 80.0L);
  long double start = g0 + 80.0L * k;
  /* the stamp resolves 4 ns */
  return (int32_t)(floorl(start / 4) * 4 - write_ns);
}

static void test_txg(void) {
  struct txg g;
  for (int trial = 0; trial < 6; trial++) {
    static const double ppm[6] = {0, 70, -70, 150, -150, 30};
    int32_t lmin_primer = 2687, lmin_frame = 2919;
    sim_grid0 = 13.0L;
    sim_rate = ppm[trial] * 1e-6L;
    txg_reset(&g);
    long double now = 1e6L;
    assert(!txg_ready(&g));
    for (int i = 0; i < 40; i++) {
      now += 1e9L + (rnd() % 1000) * 5;
      txg_learn(&g, sim_start(now, lmin_frame, 3));
    }
    assert(txg_ready(&g) && g.lmin >= lmin_frame - 8 && g.lmin <= lmin_frame + 12);
    int late = 0;
    for (int i = 0; i < 400; i++) {
      now += 1e9L + (rnd() % 1000) * 5;
      int32_t first = sim_start(now, lmin_primer, 3), planned;
      uint32_t ticks = txg_plan(&g, first, 40000, &planned);
      assert(ticks >= 40000 && ticks < 40016);
      int32_t got = sim_start(now + ticks * 5.0L, lmin_frame, 3);
      txg_result(&g, planned, got, ticks);
      if (i >= 100) {
        assert(got - planned <= 8 && got - planned >= -8);
        late++;
      }
    }
    assert(late == 300 && g.off_slot <= 2);
    /* the learned drift, ns per 65536 ticks (327.68 us) */
    double want = ppm[trial] * 1e-6 * 327680.0;
    assert(fabs(g.rate_q8 / 256.0 - want) < 6.0);
  }
  /* no information about the grid: still a plan, inside one period */
  txg_reset(&g);
  g.lmin = 2919;
  int32_t planned;
  uint32_t t = txg_plan(&g, 2700, 100, &planned);
  assert(t >= 100 && t < 116 && planned >= 2919 + 35 && planned <= 2919 + 45);
}

int main(void) {
  setvbuf(stdout, NULL, _IONBF, 0);
  test_div();
  test_math();
  test_clock();
  test_coast();
  test_bend();
  test_civil();
  test_nmea();
  test_ubx();
  test_txg();
  test_ntp();
  test_ptp();
  puts("clock tests passed");
  return 0;
}
