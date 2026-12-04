// SPDX-License-Identifier: MIT-0
// Cycle-level interpreter for the PRU instructions these programs use, with
// the encodings pasm 0.87 emits (pasmop.c). Every instruction takes one cycle
// except loads and stores, whose cost the test supplies. The eCAP TSCTR
// advances once per cycle, as both run from the ICSS OCP clock.
#pragma once
#include <stdint.h>

enum { SIM_DRAM, SIM_ECAP, SIM_CFG, SIM_OCP };

struct sim;
struct sim_hooks {
  /* cycles an access waits before it takes effect (pre) and after (post) */
  void (*cost)(struct sim* s, int kind, int write, uint32_t addr, uint32_t* pre, uint32_t* post);
  int (*pin16)(struct sim* s, uint64_t cyc);                /* R31 bit 16 */
  uint32_t (*ocp_read)(struct sim* s, uint32_t addr);
  void (*ocp_write)(struct sim* s, uint32_t addr, uint32_t val, uint64_t issue, uint64_t done);
};

struct sim {
  const uint32_t* text;
  uint32_t words;
  uint32_t pc;
  uint8_t r[128];        /* r0..r31, little endian */
  uint8_t* dram;         /* own data RAM, 8 KB */
  uint64_t cyc;
  uint32_t tsctr0;       /* TSCTR at cycle 0 */
  uint16_t ecctl1, ecctl2, ecflg;
  uint32_t cap1;
  uint32_t syscfg;
  uint64_t cap_at[4096]; /* pending PPS edges, cycle numbers, ascending */
  int cap_n, cap_i;
  int halted, error;
  uint64_t last_issue;   /* cycle the last load/store started */
  struct sim_hooks h;
  void* ctx;
};

void sim_init(struct sim* s, const uint32_t* text, uint32_t words, uint8_t* dram);
static inline uint32_t sim_tsctr(const struct sim* s, uint64_t cyc) { return s->tsctr0 + (uint32_t)cyc; }
/* one instruction; 0, or -1 with s->error set */
int sim_step(struct sim* s);
void sim_pps(struct sim* s, uint64_t at);
uint32_t sim_reg(const struct sim* s, int n);
