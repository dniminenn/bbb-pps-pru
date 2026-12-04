// SPDX-License-Identifier: MIT-0
// When a transmission will start. The MAC starts a frame on an 80 ns grid
// kept by the PHY's clock, at the first grid point after the frame is ready,
// which is a fixed time (by length) after the write that hands it over. A
// frame sent just before shows where the grid is; the next write is then
// placed so its frame is ready mid-way between two points. Pure.
#pragma once
#include <stdint.h>

#define TXG_PERIOD 80 /* ns */

struct txg {
  int32_t lmin;      /* ns from the write to ready, for the frame length in use */
  uint32_t samples;  /* starts lmin was learned from */
  int32_t rate_q8;   /* grid drift against our ticks, ns per 65536 ticks, Q8 */
  uint32_t planned, on_slot, off_slot;
  int32_t last_err;
};

void txg_reset(struct txg* g);
/* A frame of that length started `latency` ns after its write, not planned. */
void txg_learn(struct txg* g, int32_t latency);
int txg_ready(const struct txg* g);
/* The frame before started `first` ns after its own write. Returns how many
 * ticks (5 ns) after that write, at least min_ticks, to make the next one,
 * and *latency: the ns from the next write to its frame's start. */
uint32_t txg_plan(const struct txg* g, int32_t first, uint32_t min_ticks, int32_t* latency);
/* What the planned frame did: `latency` as measured, `ticks` as planned. */
void txg_result(struct txg* g, int32_t planned, int32_t latency, uint32_t ticks);
