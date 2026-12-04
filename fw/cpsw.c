// SPDX-License-Identifier: MIT-0
// Sequence after TRM 14.4.6. The MMU is off, so descriptors (CPPI RAM) and
// buffers (DDR) are uncached: no cache maintenance anywhere in this file.
#include "cpsw.h"
#include "eth.h"
#include "hw.h"
#include "lib.h"
#include "status.h"

#define NRX 128
#define PHY_BMCR 0
#define PHY_BMSR 1
#define PHY_ID1 2
#define PHY_ID2 3
#define PHY_ANAR 4
#define PHY_ANLPAR 5
#define BMSR_LINK 0x0004
#define BMSR_ANDONE 0x0020

#define FAIL(stage, step) ((uint32_t)(stage) << 16 | (uint32_t)(step))
#define barrier() __asm__ volatile("dsb" ::: "memory")

struct bd {
  volatile uint32_t next, buf, len, flags;
};

static struct bd* const tx_bd = (struct bd*)CPPI_RAM;
static struct bd* const rx_bd = (struct bd*)(CPPI_RAM + sizeof(struct bd));
static struct bd *rx_head, *rx_tail;
static uint8_t rx_buf[NRX][CPSW_BUF] __attribute__((aligned(64)));
static int phy = -1;
static uint32_t phy_id;

static uint32_t addr(const volatile void* p) { return (uint32_t)(uintptr_t)p; }

/* 0 once the bits in `mask` read clear, -1 after `us` microseconds */
static int wait_clear(volatile uint32_t* r, uint32_t mask, uint32_t us) {
  uint32_t t0 = ticks(), n = us * (tick_hz / 1000000);
  while (*r & mask)
    if ((uint32_t)(ticks() - t0) > n) return -1;
  return 0;
}

static int mdio_read(int a, int reg) {
  if (wait_clear(&MDIO_USERACCESS0, MDIO_GO, 10000)) return -1;
  MDIO_USERACCESS0 = MDIO_GO | (uint32_t)reg << 21 | (uint32_t)a << 16;
  if (wait_clear(&MDIO_USERACCESS0, MDIO_GO, 10000)) return -1;
  uint32_t v = MDIO_USERACCESS0;
  return (v & MDIO_ACK) ? (int)(v & 0xFFFF) : -1;
}

static int mdio_write(int a, int reg, uint16_t v) {
  if (wait_clear(&MDIO_USERACCESS0, MDIO_GO, 10000)) return -1;
  MDIO_USERACCESS0 = MDIO_GO | MDIO_WRITE | (uint32_t)reg << 21 | (uint32_t)a << 16 | v;
  return wait_clear(&MDIO_USERACCESS0, MDIO_GO, 10000);
}

static void ale_write(int idx, const uint32_t w[3]) {
  ALE_TBLW0 = w[0];
  ALE_TBLW1 = w[1];
  ALE_TBLW2 = w[2];
  ALE_TBLCTL = ALE_TBL_WRITE | (uint32_t)idx;
}

static void rx_ring_init(void) {
  for (int i = 0; i < NRX; i++) {
    rx_bd[i].next = i + 1 < NRX ? addr(&rx_bd[i + 1]) : 0;
    rx_bd[i].buf = addr(rx_buf[i]);
    rx_bd[i].len = CPSW_BUF;
    rx_bd[i].flags = BD_OWNER;
  }
  rx_head = &rx_bd[0];
  rx_tail = &rx_bd[NRX - 1];
}

static int phy_setup(void) {
  /* the state machine polls all 32 addresses in turn; give it a round */
  delay_us(20000);
  uint32_t alive = MDIO_ALIVE;
  phy = -1;
  for (int a = 0; a < 32 && phy < 0; a++)
    if (alive & BIT(a)) phy = a;
  for (int a = 0; a < 32 && phy < 0; a++)
    if (mdio_read(a, PHY_ID1) >= 0) phy = a;
  status_set(ST_MDIO, alive);
  if (phy < 0) return 1;
  int id1 = mdio_read(phy, PHY_ID1), id2 = mdio_read(phy, PHY_ID2);
  if (id1 < 0 || id2 < 0) return 2;
  phy_id = (uint32_t)id1 << 16 | (uint32_t)id2;
  if (mdio_write(phy, PHY_BMCR, 0x8000)) return 3;
  int b = 0x8000;
  for (int i = 0; i < 50 && (b < 0 || (b & 0x8000)); i++) {
    delay_us(10000);
    b = mdio_read(phy, PHY_BMCR);
  }
  if (b < 0 || (b & 0x8000)) return 4;
  /* 10 and 100, half and full, IEEE 802.3 selector */
  if (mdio_write(phy, PHY_ANAR, 0x01E1)) return 5;
  if (mdio_write(phy, PHY_BMCR, 0x1200)) return 6; /* autonegotiate, restart */
  status_set(ST_PHY, (uint32_t)phy << 24 | (phy_id & 0xFFFF));
  return 0;
}

/* The frame the DMA reads when a transmission starts is kept in on-chip RAM
 * (7.2, no wait states): DDR makes the read wait whenever it refreshes. */
#define TX_OCMC ((uint8_t*)0x40308000u)
static int tx_ocmc;

int cpsw_tx_onchip(void) { return tx_ocmc; }

uint32_t cpsw_init(const uint8_t mac[6]) {
  tx_ocmc = hw_module_enable(&CM_PER_OCMCRAM_CLKCTRL) == 0;
  hw_domain_wake(&CM_PER_CPSW_CLKSTCTRL);
  if (hw_module_enable(&CM_PER_CPGMAC0_CLKCTRL)) return FAIL(ST_CPSW_CLK, 1);
  status_set(ST_CPSW_CLK, CM_PER_CPGMAC0_CLKCTRL);

  /* 14.3.2.18: the three submodules, then the switch, then the subsystem */
  DMA_TX_CONTROL = 0;
  DMA_RX_CONTROL = 0;
  SL_SOFT_RESET(CPSW_SL1) = 1;
  if (wait_clear(&SL_SOFT_RESET(CPSW_SL1), 1, 10000)) return FAIL(ST_CPSW_RESET, 1);
  SL_SOFT_RESET(CPSW_SL2) = 1;
  if (wait_clear(&SL_SOFT_RESET(CPSW_SL2), 1, 10000)) return FAIL(ST_CPSW_RESET, 2);
  DMA_SOFT_RESET = 1;
  if (wait_clear(&DMA_SOFT_RESET, 1, 10000)) return FAIL(ST_CPSW_RESET, 3);
  SS_SOFT_RESET = 1;
  if (wait_clear(&SS_SOFT_RESET, 1, 10000)) return FAIL(ST_CPSW_RESET, 4);
  WR_SOFT_RESET = 1;
  if (wait_clear(&WR_SOFT_RESET, 1, 10000)) return FAIL(ST_CPSW_RESET, 5);
  /* no-idle, no-standby: what Linux sets while the interface is up */
  WR_CONTROL = 1u << 2 | 1u;
  status_set(ST_CPSW_RESET, 0);

  WR_C0_RX_THRESH_EN = 0;
  WR_C0_RX_EN = 0;
  WR_C0_TX_EN = 0;
  WR_C0_MISC_EN = 0;
  DMA_TX_INTMASK_CLEAR = 0xFF;
  DMA_RX_INTMASK_CLEAR = 0xFFFF;
  DMA_DMA_INTMASK_CLEAR = 3;
  SS_CONTROL = 0; /* VLAN unaware */
  SS_STAT_PORT_EN = 3;

  /* Unicast to us and broadcast go to the host port. Nothing is learned, so
   * the table holds only these two entries. */
  static const uint8_t bcast[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
  uint32_t w[3];
  ALE_CONTROL = ALE_CLEAR_TABLE;
  (void)ALE_CONTROL; /* stalls until the clear is done */
  /* bypass: every frame reaches the host, which cpts.c depends on */
  ALE_CONTROL = ALE_ENABLE | ALE_BYPASS;
  ale_ucast(w, mac, 0);
  ale_write(0, w);
  ale_mcast(w, bcast, 1, 0);
  ale_write(1, w);
  ALE_PORTCTL(0) = ALE_PORT_FORWARD | ALE_NO_LEARN;
  ALE_PORTCTL(1) = ALE_PORT_FORWARD | ALE_NO_LEARN;
  ALE_PORTCTL(2) = 0;
  status_set(ST_ALE, ALE_CONTROL);

  uint32_t lo, hi;
  mac_to_sa(mac, &lo, &hi);
  P1_SA_LO = lo;
  P1_SA_HI = hi;
  SL_RX_MAXLEN(CPSW_SL1) = 1522;
  SL_MACCONTROL(CPSW_SL1) = 0; /* GMII_EN once the link is known */
  SL_MACCONTROL(CPSW_SL2) = 0;

  for (int ch = 0; ch < 8; ch++) {
    TX_HDP(ch) = 0;
    RX_HDP(ch) = 0;
    TX_CP(ch) = 0;
    RX_CP(ch) = 0;
  }
  DMA_RX_BUFFER_OFFSET = 0;
  rx_ring_init();
  tx_bd->next = 0;
  tx_bd->flags = 0;
  DMA_TX_CONTROL = 1;
  DMA_RX_CONTROL = 1;
  barrier();
  RX_HDP(0) = addr(rx_head);
  status_set(ST_CPDMA, DMA_STATUS);

  /* MDIO_CLK = 125 MHz main clock / (124 + 1) */
  MDIO_CONTROL = MDIO_ENABLE | 124;
  int e = phy_setup();
  if (e) return FAIL(ST_PHY, e);
  return 0;
}

int cpsw_phy_addr(void) { return phy; }
uint32_t cpsw_phy_id(void) { return phy_id; }

void cpsw_link_restart(void) { mdio_write(phy, PHY_BMCR, 0x1200); }

int cpsw_link_poll(struct link* l) {
  struct link n = {0, 0, 0};
  int b = mdio_read(phy, PHY_BMSR);
  /* the link bit latches low: a second read gives the state now */
  if (b >= 0 && !(b & BMSR_LINK)) b = mdio_read(phy, PHY_BMSR);
  if (b >= 0 && (b & BMSR_LINK) && (b & BMSR_ANDONE)) {
    int anar = mdio_read(phy, PHY_ANAR), lpa = mdio_read(phy, PHY_ANLPAR);
    if (anar >= 0 && lpa >= 0) {
      n.up = 1;
      n.speed = phy_resolve((uint16_t)anar, (uint16_t)lpa, &n.full);
    }
  }
  if (n.up == l->up && n.speed == l->speed && n.full == l->full) return 0;
  SL_MACCONTROL(CPSW_SL1) = 0;
  if (n.up) SL_MACCONTROL(CPSW_SL1) = MAC_GMII_EN | (n.full ? MAC_FULLDUPLEX : 0);
  *l = n;
  return 1;
}

int cpsw_rx(const uint8_t** frame) {
  struct bd* d = rx_head;
  uint32_t f = d->flags;
  if (f & BD_OWNER) return 0;
  *frame = (const uint8_t*)(uintptr_t)(d->buf + ((d->len >> 16) & 0x7FF));
  if ((f & (BD_SOP | BD_EOP)) != (BD_SOP | BD_EOP) || (f & (BD_RX_ERRS | BD_TDOWN))) return -1;
  int len = (int)(f & BD_LEN_MASK);
  if (f & BD_PASS_CRC) len -= 4;
  return len >= 14 ? len : -1;
}

void cpsw_rx_done(void) {
  struct bd* d = rx_head;
  uint32_t f = d->flags;
  struct bd* nx = (struct bd*)(uintptr_t)d->next;
  RX_CP(0) = addr(d);
  d->next = 0;
  d->len = CPSW_BUF;
  d->flags = BD_OWNER;
  barrier();
  if (d == rx_tail) {
    /* every buffer was full and the channel stopped after this one */
    rx_head = d;
    RX_HDP(0) = addr(d);
    return;
  }
  rx_head = nx;
  /* the channel stopped here before more buffers were added behind (14.4.2) */
  if (f & BD_EOQ) RX_HDP(0) = addr(nx);
  rx_tail->next = addr(d);
  rx_tail = d;
}

static void tx_teardown(void) {
  DMA_TX_TEARDOWN = 0;
  uint32_t t0 = ticks();
  while (TX_CP(0) != CP_TEARDOWN && (uint32_t)(ticks() - t0) < tick_hz / 100) {}
  TX_CP(0) = CP_TEARDOWN;
}

uint32_t cpsw_tx_arm(const uint8_t* frame, int len) {
  if (len < 60 || len > CPSW_BUF || TX_HDP(0) != 0) return 0;
  tx_bd->next = 0;
  if (tx_ocmc) {
    memcpy(TX_OCMC, frame, (size_t)len);
    frame = TX_OCMC;
  }
  tx_bd->buf = addr(frame);
  tx_bd->len = (uint32_t)len;
  tx_bd->flags = BD_SOP | BD_EOP | BD_OWNER | BD_TO_PORT_EN | BD_TO_PORT(1) | (uint32_t)len;
  barrier();
  return addr(tx_bd);
}

uint32_t cpsw_tx_hdp_addr(void) { return CPSW_STATERAM; }

void cpsw_tx_go(uint32_t d) { TX_HDP(0) = d; }

int cpsw_tx_wait(void) {
  /* 10 ms: a full frame at 10 Mb/s takes 1.2 */
  uint32_t t0 = ticks();
  while (tx_bd->flags & BD_OWNER)
    if ((uint32_t)(ticks() - t0) > tick_hz / 100) {
      tx_teardown();
      return -1;
    }
  TX_CP(0) = addr(tx_bd);
  return 0;
}

int cpsw_tx(const uint8_t* frame, int len) {
  uint32_t d = cpsw_tx_arm(frame, len);
  if (!d) return -1;
  cpsw_tx_go(d);
  return cpsw_tx_wait();
}
