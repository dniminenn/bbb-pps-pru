// SPDX-License-Identifier: MIT-0
#include "pru_proto.h"
#include "pru_abi.h"

/* With the MMU off every access is strongly ordered; the barriers keep it so
 * if the PRU RAMs are ever mapped as normal memory. */
#if defined(__arm__)
#define BARRIER() __asm__ volatile("dsb" ::: "memory")
#else
#define BARRIER() __asm__ volatile("" ::: "memory")
#endif

#define W(off) ((off) / 4)

int pru_seq_copy_fn(pru_ld_fn ld, void* ctx, uint32_t off, uint32_t* out, unsigned n,
                    unsigned tries, uint32_t* seq_out) {
  for (unsigned i = 0; i < tries; i++) {
    uint32_t s1 = ld(ctx, off);
    if (s1 == 0) return 0;
    if (s1 & 1) continue;
    BARRIER();
    for (unsigned k = 0; k < n; k++) out[k] = ld(ctx, off + 4 + 4 * k);
    BARRIER();
    if (ld(ctx, off) == s1) {
      *seq_out = s1;
      return 1;
    }
  }
  return -1;
}

static uint32_t ram_ld(void* ctx, uint32_t off) {
  return ((const volatile uint32_t*)ctx)[W(off)];
}

int pru_seq_copy(const volatile uint32_t* ram, uint32_t off, uint32_t* out, unsigned n,
                 uint32_t* seq_out) {
  /* a writer holds the block odd for a few dozen PRU cycles */
  return pru_seq_copy_fn(ram_ld, (void*)(uintptr_t)ram, off, out, n, 1000, seq_out);
}

int pru_pps_read(const volatile uint32_t* dram0, struct pru_pps* p) {
  uint32_t w[3];
  int e = pru_seq_copy(dram0, P0_PPS_SEQ, w, 3, &p->seq);
  if (e == 1) {
    p->count = w[0];
    p->cap = w[1];
    p->det = w[2];
  }
  return e;
}

int pru_tcxo_read(const volatile uint32_t* dram0, struct pru_tcxo* t) {
  uint32_t w[4];
  int e = pru_seq_copy(dram0, P0_TC_SEQ, w, 4, &t->seq);
  if (e == 1) {
    t->edges = w[0];
    t->tsctr = w[1];
    t->tmo = w[2];
    t->glitch = w[3];
  }
  return e;
}

int pru_mbox_busy(const volatile uint32_t* dram1) {
  return dram1[W(P1_REQ)] != dram1[W(P1_ACK)];
}

uint32_t pru_mbox_send(volatile uint32_t* dram1, uint32_t op, uint32_t a0, uint32_t a1,
                       uint32_t a2, uint32_t a3) {
  if (pru_mbox_busy(dram1)) return 0;
  uint32_t seq = dram1[W(P1_ACK)] + 1;
  if (seq == 0) seq = 1; /* 0 would match a cleared ABORT word */
  dram1[W(P1_OP)] = op;
  dram1[W(P1_ARG0)] = a0;
  dram1[W(P1_ARG1)] = a1;
  dram1[W(P1_ARG2)] = a2;
  dram1[W(P1_ARG3)] = a3;
  BARRIER();
  dram1[W(P1_REQ)] = seq; /* PRU1 reads the arguments only after it sees this */
  BARRIER();
  return seq;
}

int pru_mbox_poll(const volatile uint32_t* dram1, uint32_t seq, struct pru_res* r) {
  if (dram1[W(P1_ACK)] != seq) return 0;
  BARRIER();
  r->status = dram1[W(P1_STATUS)];
  for (int i = 0; i < 4; i++) r->res[i] = dram1[W(P1_RES0) + i];
  return 1;
}

void pru_mbox_abort(volatile uint32_t* dram1, uint32_t seq) {
  dram1[W(P1_ABORT)] = seq;
  BARRIER();
}
