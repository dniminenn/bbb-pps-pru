// SPDX-License-Identifier: MIT-0
// The ARM side of the PRU shared-memory protocols (layout in pru_abi.h).
// Everything here takes a pointer to a PRU data RAM, so it runs unchanged
// against the host test's simulated RAM.
#pragma once
#include <stdint.h>

/* Reads a block written as: seq odd, words, seq even. Calls ld(ctx, byte
 * offset) for every load. Copies n words following the seq word at `off`
 * into out. 1: consistent copy, *seq_out its sequence; 0: nothing published
 * yet; -1: the writer was always busy (tries reads). */
typedef uint32_t (*pru_ld_fn)(void* ctx, uint32_t off);
int pru_seq_copy_fn(pru_ld_fn ld, void* ctx, uint32_t off, uint32_t* out, unsigned n,
                    unsigned tries, uint32_t* seq_out);
int pru_seq_copy(const volatile uint32_t* ram, uint32_t off, uint32_t* out, unsigned n,
                 uint32_t* seq_out);

struct pru_pps {
  uint32_t seq;   /* even, nonzero once a pulse was seen */
  uint32_t count; /* pulses since PRU0 started */
  uint32_t cap;   /* TSCTR latched at the rising edge */
  uint32_t det;   /* TSCTR when PRU0 serviced it */
};
struct pru_tcxo {
  uint32_t seq;
  uint32_t edges;  /* falling edges, a multiple of P0_SNAP_EDGES */
  uint32_t tsctr;  /* TSCTR on detecting that edge */
  uint32_t tmo;    /* a change since the last snapshot: one edge took the slow path */
  uint32_t glitch; /* rises rejected so far; the edge count is unaffected */
};
/* 1, 0 or -1 as pru_seq_copy */
int pru_pps_read(const volatile uint32_t* dram0, struct pru_pps* p);
int pru_tcxo_read(const volatile uint32_t* dram0, struct pru_tcxo* t);

/* PRU1 mailbox. One request in flight; a sequence number names it. */
struct pru_res {
  uint32_t status; /* P1_ST_* */
  uint32_t res[4]; /* P1_RES0..3 */
};
int pru_mbox_busy(const volatile uint32_t* dram1);
/* The request's sequence number, or 0 if one is still in flight. */
uint32_t pru_mbox_send(volatile uint32_t* dram1, uint32_t op, uint32_t a0, uint32_t a1,
                       uint32_t a2, uint32_t a3);
/* 1 and *r filled once request `seq` is done, else 0. */
int pru_mbox_poll(const volatile uint32_t* dram1, uint32_t seq, struct pru_res* r);
/* A fire still waiting for its target gives up with P1_ST_ABORTED. */
void pru_mbox_abort(volatile uint32_t* dram1, uint32_t seq);
