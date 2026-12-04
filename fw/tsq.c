// SPDX-License-Identifier: MIT-0
#include "tsq.h"

void tsq_put(struct tsq* q, uint32_t ts, uint16_t seq) {
  if (tsq_len(q) == TSQ_N) {
    q->tail++;
    q->dropped++;
  }
  q->e[q->head & (TSQ_N - 1)].ts = ts;
  q->e[q->head & (TSQ_N - 1)].seq = seq;
  q->head++;
  q->puts++;
}

int tsq_take(struct tsq* q, uint16_t seq, uint32_t* ts) {
  for (uint32_t i = q->tail; i != q->head; i++) {
    if (q->e[i & (TSQ_N - 1)].seq != seq) continue;
    *ts = q->e[i & (TSQ_N - 1)].ts;
    if (i == q->tail) q->in_order++;
    else q->resynced++;
    q->tail = i + 1;
    return 1;
  }
  q->missed++;
  return 0;
}

void tsq_pass(struct tsq* q, uint16_t seq) {
  if (q->tail != q->head && q->e[q->tail & (TSQ_N - 1)].seq == seq) {
    q->tail++;
    q->in_order++;
  } else {
    q->pass_miss++;
  }
}
