// SPDX-License-Identifier: MIT-0
#include "cpts.h"
#include "hw.h"

/* CPTS (14.5.3), port 1 (14.5.6.17, 14.5.6.23), TS_LTYPE (14.5.8.12) */
#define CPTS_CONTROL REG(CPSW_CPTS + 0x04)
#define CPTS_TS_PUSH REG(CPSW_CPTS + 0x0C)
#define CPTS_INTSTAT_RAW REG(CPSW_CPTS + 0x20)
#define CPTS_INT_ENABLE REG(CPSW_CPTS + 0x28)
#define CPTS_EVENT_POP REG(CPSW_CPTS + 0x30)
#define CPTS_EVENT_LOW REG(CPSW_CPTS + 0x34)
#define CPTS_EVENT_HIGH REG(CPSW_CPTS + 0x38)
#define SS_TS_LTYPE REG(CPSW_SS + 0x2C)
#define P1_CONTROL REG(CPSW_PORT + 0x100)
#define P1_TS_SEQ_MTYPE REG(CPSW_PORT + 0x11C)
#define P1_TS_RX_EN BIT(0)
#define P1_TS_TX_EN BIT(1)
#define P1_TS_LTYPE1_EN BIT(2)
#define P1_VLAN_LTYPE1_EN BIT(20)
#define SS_VLAN_LTYPE REG(CPSW_SS + 0x28)

#define EV_TYPE(hi) (((hi) >> 20) & 0xF)
enum { EV_PUSH = 0, EV_ROLL = 1, EV_HALF = 2, EV_HW = 3, EV_RX = 4, EV_TX = 5 };
#define FIFO_DEPTH 16

static struct cpts_stats st;
static struct tsq rxq, txq;
static uint32_t push_ts;
static int push_seen;

/* `at`: where the frame's IPv4 header starts, from cpts_stamped() */
static uint16_t label(const uint8_t* f, int at) {
  return (uint16_t)(f[at + CPTS_SEQ_OFF] << 8 | f[at + CPTS_SEQ_OFF + 1]);
}

void cpts_init(void) {
  rxq = (struct tsq){0};
  txq = (struct tsq){0};
  CPTS_CONTROL = 0;
  CPTS_INT_ENABLE = 0;
  CPTS_CONTROL = 1;
  SS_TS_LTYPE = 0x0800;
  SS_VLAN_LTYPE = 0x81008100;
  P1_TS_SEQ_MTYPE = (uint32_t)CPTS_SEQ_OFF << 16 | BIT(5);
  /* the same frames behind one VLAN tag are stamped too */
  P1_CONTROL = P1_TS_RX_EN | P1_TS_TX_EN | P1_TS_LTYPE1_EN | P1_VLAN_LTYPE1_EN;
}

#define RECENT_RX 16
static uint32_t recent_rx[RECENT_RX], recent_n;

void cpts_poll(void) {
  uint32_t n = 0;
  while ((CPTS_INTSTAT_RAW & 1) && n < 4 * FIFO_DEPTH) {
    uint32_t lo = CPTS_EVENT_LOW, hi = CPTS_EVENT_HIGH;
    CPTS_EVENT_POP = 1;
    n++;
    switch (EV_TYPE(hi)) {
      case EV_RX:
        st.rx_events++; st.last_rx = lo;
        recent_rx[recent_n++ % RECENT_RX] = lo;
        tsq_put(&rxq, lo, (uint16_t)hi);
        break;
      case EV_TX: st.tx_events++; st.last_tx = lo; tsq_put(&txq, lo, (uint16_t)hi); break;
      case EV_PUSH: st.pushes++; push_ts = lo; push_seen = 1; break;
      case EV_ROLL:
      case EV_HALF: st.rollovers++; break;
      default: st.other++; break;
    }
  }
  st.events += n;
  if (n > st.max_drain) st.max_drain = n;
  if (n >= FIFO_DEPTH) st.full_drains++;
}

int cpts_stamped(const uint8_t* f, int len) {
  int at = len >= 18 && f[12] == 0x81 && f[13] == 0x00 ? 18 : 14;
  if (len < at + CPTS_SEQ_OFF + 2 || f[at - 2] != 0x08 || f[at - 1] != 0x00 || (f[at] & 0x0F) != 5) return 0;
  return at;
}

/* A frame in the ring has its event in the FIFO already: the event is raised
 * while the frame is still arriving. */
int cpts_rx_stamp(const uint8_t* f, int len, uint32_t* ts) {
  int at = cpts_stamped(f, len);
  if (!at) return 0;
  cpts_poll();
  return tsq_take(&rxq, label(f, at), ts);
}

void cpts_rx_pass(const uint8_t* f, int len) {
  int at = cpts_stamped(f, len);
  if (!at) return;
  cpts_poll();
  tsq_pass(&rxq, label(f, at));
}

void cpts_tx_flush(void) {
  cpts_poll();
  txq.tail = txq.head;
}

int cpts_tx_stamp(const uint8_t* f, int len, uint32_t* ts, uint32_t us) {
  int at = cpts_stamped(f, len);
  if (!at) return 0;
  uint32_t t0 = ticks(), lim = us * (tick_hz / 1000000);
  for (;;) {
    cpts_poll();
    if (tsq_len(&txq)) {
      if (tsq_take(&txq, label(f, at), ts)) return 1;
      txq.tail = txq.head; /* only one frame is ever in flight */
    }
    if ((uint32_t)(ticks() - t0) > lim) break;
  }
  st.tx_missed++;
  return 0;
}

void cpts_push_clear(void) {
  cpts_poll();
  push_seen = 0;
}

int cpts_push_get(uint32_t* ts) {
  cpts_poll();
  if (!push_seen) return 0;
  *ts = push_ts;
  return 1;
}

int cpts_now(uint32_t* ts) {
  cpts_poll();
  push_seen = 0;
  CPTS_TS_PUSH = 1;
  uint32_t t0 = ticks();
  while (!push_seen) {
    cpts_poll();
    if ((uint32_t)(ticks() - t0) > tick_hz / 1000) return 0;
  }
  *ts = push_ts;
  return 1;
}

void cpts_regs(uint32_t r[5]) {
  r[0] = CPTS_CONTROL;
  r[1] = SS_TS_LTYPE;
  r[2] = P1_CONTROL;
  r[3] = P1_TS_SEQ_MTYPE;
  r[4] = REG(CM_DPLL + 0x020);
}

const struct cpts_stats* cpts_get_stats(void) { return &st; }
const struct tsq* cpts_rx_queue(void) { return &rxq; }

uint32_t cpts_rx_before(uint32_t ts) {
  uint32_t best = UINT32_MAX, have = recent_n < RECENT_RX ? recent_n : RECENT_RX;
  for (uint32_t i = 0; i < have; i++) {
    uint32_t d = ts - recent_rx[i];
    if (d < 0x80000000u && d < best) best = d;
  }
  return best;
}
