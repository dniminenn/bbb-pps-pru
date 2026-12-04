// SPDX-License-Identifier: MIT-0
// Pairs CPTS events with frames. The hardware raises one event per IPv4 frame,
// in wire order, labelled with 16 bits taken from the frame. Pure.
#pragma once
#include <stdint.h>

#define TSQ_N 64 /* power of two */

struct tsq {
  struct { uint32_t ts; uint16_t seq; } e[TSQ_N];
  uint32_t head, tail; /* put at head, take from tail */
  uint32_t puts, in_order, resynced, missed, dropped, pass_miss;
};

void tsq_put(struct tsq* q, uint32_t ts, uint16_t seq);
/* The stamp of the next frame, whose label is `seq`. Events ahead of it that
 * belong to frames never seen are discarded. 1 with *ts, or 0: then nothing is
 * consumed, so a frame without an event does not cost the next frame its own. */
int tsq_take(struct tsq* q, uint16_t seq, uint32_t* ts);
/* A frame whose stamp is not wanted: its event goes if it is the oldest one.
 * It never searches, so a frame that lost its event cannot take a later one. */
void tsq_pass(struct tsq* q, uint16_t seq);
static inline uint32_t tsq_len(const struct tsq* q) { return q->head - q->tail; }
