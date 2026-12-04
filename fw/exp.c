// SPDX-License-Identifier: MIT-0
#include "exp.h"
#include "config.h"
#include "cpsw.h"
#include "cpts.h"
#include "lib.h"
#include "meas.h"
#include "proto.h"
#include "prut.h"

#define EXP_START_S 70
#define EXP_STEP_S 45
#define EVENTS 32
#define PAIRS 64

static struct { uint32_t n; struct { uint32_t up_s, kind, sync_n; } e[EVENTS]; } ev;
static struct { uint32_t n; struct { int32_t a, b; } p[PAIRS]; } pairs;

int exp_second(uint32_t up_s, int locked) {
#ifdef CFG_EXPERIMENT
  if (!locked || up_s < EXP_START_S || (up_s - EXP_START_S) % EXP_STEP_S) return 0;
  uint32_t kind = 1 + ((up_s - EXP_START_S) / EXP_STEP_S) % 2;
  if (kind == 1) {
    cpts_init(); /* the counter starts again from zero */
    prut_k_reset();
  } else {
    cpsw_link_restart();
  }
  ev.e[ev.n % EVENTS].up_s = up_s;
  ev.e[ev.n % EVENTS].kind = kind;
  ev.e[ev.n % EVENTS].sync_n = meas_sync_n();
  ev.n++;
  return 1;
#else
  (void)up_s; (void)locked;
  return 0;
#endif
}

int exp_build_primer(uint8_t* out, const uint8_t mac[6], const uint8_t ip[4]) {
  return build_discard(out, mac, ip, 0);
}

void exp_pair(int32_t a, int32_t b) {
  pairs.p[pairs.n % PAIRS].a = a;
  pairs.p[pairs.n % PAIRS].b = b;
  pairs.n++;
}

int exp_events_text(char* buf, int max) {
  struct ob o = {buf, buf + max};
  uint32_t have = ev.n < EVENTS ? ev.n : EVENTS;
  for (uint32_t i = ev.n - have; i != ev.n; i++) {
    ob_d(&o, i); ob_s(&o, " ");
    ob_d(&o, ev.e[i % EVENTS].up_s); ob_s(&o, " ");
    ob_d(&o, ev.e[i % EVENTS].kind); ob_s(&o, " ");
    ob_d(&o, ev.e[i % EVENTS].sync_n); ob_s(&o, "\n");
  }
  return (int)(o.p - buf);
}

int exp_pairs_text(char* buf, int max) {
  struct ob o = {buf, buf + max};
  uint32_t have = pairs.n < PAIRS ? pairs.n : PAIRS;
  for (uint32_t i = pairs.n - have; i != pairs.n; i++) {
    ob_d(&o, i); ob_s(&o, " ");
    ob_d(&o, pairs.p[i % PAIRS].a); ob_s(&o, " ");
    ob_d(&o, pairs.p[i % PAIRS].b); ob_s(&o, "\n");
  }
  return (int)(o.p - buf);
}
