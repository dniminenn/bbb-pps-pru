// SPDX-License-Identifier: MIT-0
// CPTS (250 MHz, 4 ns) and eCAP TSCTR (200 MHz, 5 ns) share one PLL, so
// K = 4*CPTS - 5*TSCTR, in ns, is a constant. Both counters are 32-bit and
// wrap (CPTS every 17.18 s, TSCTR every 21.47 s); 2^34 and 5*2^32 are both
// multiples of 2^32, so K taken mod 2^32 survives either wrap. That leaves the
// event's place known mod 2^32 ns, so a conversion needs a reference reading
// within +-2^31 ns (+-2.147 s) of the event. Integer arithmetic, no division
// helpers.
#pragma once
#include <stdint.h>

/* floor(x / 5) and the remainder 0..4, for any int32 x */
int32_t pru_fdiv5(int32_t x, uint32_t* rem);

/* TSCTR tick of CPTS count c: whole ticks, plus *rem_ns (0..4) ns.
 * t_ref: a TSCTR reading within +-2.147 s of the event. */
uint32_t pru_cpts_to_tsctr(uint32_t c, uint32_t k, uint32_t t_ref, uint32_t* rem_ns);
/* CPTS count at TSCTR tick t plus t_ns (0..4) ns: whole counts, plus *rem_ns
 * (0..3). c_ref: a CPTS reading within +-2.147 s of it. */
uint32_t pru_tsctr_to_cpts(uint32_t t, uint32_t t_ns, uint32_t k, uint32_t c_ref, uint32_t* rem_ns);

/* Bridge samples: TSCTR t1 before the TS_PUSH write, t3 after reading CPTS
 * back, c the push event's count. Of the samples kept, those whose bracket
 * t3 - t1 is within `slack` ticks of the narrowest are averaged, each taken at
 * its bracket centre. */
#define PRU_KF_MAX 64
struct pru_kfilt {
  uint32_t n;
  uint32_t a0;               /* 4*c - 5*t1 of the first sample */
  int32_t d2[PRU_KF_MAX];    /* centre K minus a0, half ns */
  uint32_t w[PRU_KF_MAX];
  uint32_t rejected;         /* bracket inverted or absurdly wide, or K far off */
};
void pru_kfilt_reset(struct pru_kfilt* f);
/* 0 kept, -1 refused (full, or a bad sample) */
int pru_kfilt_add(struct pru_kfilt* f, uint32_t c, uint32_t t1, uint32_t t3);
/* 1 and *k (ns mod 2^32), *wmin and *used; 0 if empty */
int pru_kfilt_get(const struct pru_kfilt* f, uint32_t slack, uint32_t* k, uint32_t* wmin,
                  uint32_t* used);

/* Extends a 32-bit counter read to 64 bits against the previous extended
 * value; valid while reads are less than half a wrap apart. */
uint64_t pru_extend(uint64_t prev, uint32_t raw);
