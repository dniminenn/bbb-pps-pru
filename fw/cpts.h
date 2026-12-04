// SPDX-License-Identifier: MIT-0
// Hardware time stamps for IPv4 frames from the CPSW's time sync unit.
// It is told that IPv4 is its time sync ethertype and that an IP header's
// first byte (0x45) is message type 5, so it stamps every IPv4 frame without
// options, in both directions, at 4 ns. Untagged frames only.
//
// The ALE must run in bypass. A frame the ALE drops keeps its event back until
// the next delivered frame, which then loses its own.
#pragma once
#include "tsq.h"
#include <stdint.h>

/* Bytes into the IP header of the 16 bits an event is labelled with: the UDP
 * checksum, the ICMP echo sequence number. */
#define CPTS_SEQ_OFF 26

struct cpts_stats {
  uint32_t events, rx_events, tx_events, pushes, rollovers, other;
  uint32_t max_drain, full_drains; /* a drain of 16 means the FIFO may have overflowed */
  uint32_t tx_missed;
  uint32_t last_rx, last_tx;
};

/* After every cpsw_init(): the switch reset clears the port's settings. */
void cpts_init(void);
/* Empty the event FIFO. */
void cpts_poll(void);
/* Whether the hardware raises an event for this frame: 0, or where its IPv4
 * header starts. */
int cpts_stamped(const uint8_t* frame, int len);
/* Receive stamp of the frame just taken from the ring. 1 with *ts, or 0. */
int cpts_rx_stamp(const uint8_t* frame, int len, uint32_t* ts);
/* The same frame when its stamp is not wanted. One or the other for every
 * frame taken from the ring, in order. */
void cpts_rx_pass(const uint8_t* frame, int len);
/* Before cpsw_tx(): forget transmit events of earlier frames. */
void cpts_tx_flush(void);
/* Transmit stamp of the frame cpsw_tx() just sent; waits up to `us`. */
int cpts_tx_stamp(const uint8_t* frame, int len, uint32_t* ts, uint32_t us);
/* A push event written by someone else (PRU1): forget older ones, then ask
 * for the newest. Only one push may be outstanding at a time. */
void cpts_push_clear(void);
int cpts_push_get(uint32_t* ts);
/* The counter now. 1 with *ts, or 0 if the event did not appear. */
int cpts_now(uint32_t* ts);
/* For the statistics page: CPTS_CONTROL, TS_LTYPE, P1_CONTROL, P1_TS_SEQ_MTYPE,
 * and the reference clock select (0: 250 MHz). */
void cpts_regs(uint32_t r[5]);
/* Counts (4 ns) from the last stamped frame that arrived before `ts` to `ts`,
 * among the events drained so far; UINT32_MAX if none. */
uint32_t cpts_rx_before(uint32_t ts);
const struct cpts_stats* cpts_get_stats(void);
const struct tsq* cpts_rx_queue(void);
