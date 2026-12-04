// SPDX-License-Identifier: MIT-0
// Measures the CPTS stamps against a PTP grandmaster without following it:
// Sync arrivals against Follow_Up times, and Delay_Req departures against
// Delay_Resp times. The pairs are served as text for analysis elsewhere.
#pragma once
#include <stdint.h>

#define MEAS_LOG 16 /* pairs kept in each direction; a page holds them all */

struct meas_pair {
  uint16_t seq;
  uint32_t ts;      /* CPTS ticks */
  uint32_t sec, ns; /* the grandmaster's time for the same event */
  int32_t corr_ns;
  uint32_t our_s, our_f; /* this clock's NTP time for it, 0 0 when not locked */
};

struct meas_log {
  struct meas_pair p[MEAS_LOG];
  uint32_t n; /* pairs ever logged */
};

struct meas_stats {
  uint32_t syncs, sync_unstamped, follow_ups, sync_pairs;
  uint32_t dreq_sent, dreq_unstamped, dresp, dreq_pairs;
};

/* `gm`: the only grandmaster clockIdentity (8 bytes) to measure against, or
 * 0 for the first one heard. */
void meas_init(const uint8_t mac[6], const uint8_t* gm);
/* How this clock reads a CPTS count as NTP time (returns 0: cannot). Optional. */
void meas_set_clock(int (*fn)(uint32_t cpts, uint32_t* sec, uint32_t* frac));
/* A received frame. `stamped` and `ts` are its CPTS receive stamp. */
void meas_rx(const uint8_t* f, int len, int stamped, uint32_t ts);
/* Once a second: whether a Delay_Req is due, and its sequence number. */
int meas_dreq_due(uint16_t* seq);
/* The Delay_Req went out, with or without a stamp. */
void meas_dreq_sent(uint16_t seq, int stamped, uint32_t ts);
/* "n seq ts sec ns corr our_s our_f" lines, oldest first. Returns the length. */
int meas_text(char* buf, int max, int delay);
/* Sync pairs logged so far: the `n` the next one will carry. */
uint32_t meas_sync_n(void);
const struct meas_stats* meas_get_stats(void);
