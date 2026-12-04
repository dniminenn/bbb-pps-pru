// SPDX-License-Identifier: MIT-0
#include "hw.h"
#include "eth.h"

uint32_t tick_hz;
static uint32_t tick_us;

int hw_module_enable(volatile uint32_t* clkctrl) {
  *clkctrl = (*clkctrl & ~3u) | MODULEMODE_ENABLE;
  /* no time base yet: a count of slow device reads, far longer than needed */
  for (int i = 0; i < 1000000; i++)
    if (IDLEST(*clkctrl) == 0) return 0;
  return -1;
}

/* Off, so a clock mux can change under it. */
static void module_disable(volatile uint32_t* clkctrl) {
  *clkctrl &= ~3u;
  for (int i = 0; i < 1000000; i++)
    if (IDLEST(*clkctrl) == 3) return;
}

void hw_domain_wake(volatile uint32_t* clkstctrl) {
  *clkstctrl = (*clkstctrl & ~3u) | CLKTRCTRL_SW_WKUP;
}

static int spin(volatile uint32_t* r, uint32_t mask) {
  for (int i = 0; i < 1000000; i++)
    if (!(*r & mask)) return 0;
  return -1;
}

int hw_init(void) {
  if (hw_module_enable(&CM_WKUP_CONTROL_CLKCTRL)) return -1;
  hw_domain_wake(&CM_PER_L4LS_CLKSTCTRL);
  if (hw_module_enable(&CM_PER_L4LS_CLKCTRL)) return -2;
  static const uint32_t xtal[4] = {19200000, 24000000, 25000000, 26000000};
  tick_hz = xtal[(CTRL_STATUS >> 22) & 3];
  tick_us = (tick_hz + 999999) / 1000000;

  /* the mux is changed only while the timer is off, then the timer from reset */
  if ((CLKSEL_TIMER2_CLK & 3) != 1) {
    module_disable(&CM_PER_TIMER2_CLKCTRL);
    CLKSEL_TIMER2_CLK = 1; /* CLK_M_OSC */
  }
  if (hw_module_enable(&CM_PER_TIMER2_CLKCTRL)) return -3;
  TMR_TIOCP_CFG = TIOCP_SOFTRESET;
  if (spin(&TMR_TIOCP_CFG, TIOCP_SOFTRESET)) return -4;
  TMR_IRQENABLE_CLR = 7;
  if (spin(&TMR_TWPS, 0x1F)) return -5;
  TMR_TLDR = 0;
  if (spin(&TMR_TWPS, 0x1F)) return -5;
  TMR_TCRR = 0;
  if (spin(&TMR_TWPS, 0x1F)) return -5;
  TMR_TCLR = TCLR_AR | TCLR_ST;
  if (spin(&TMR_TWPS, 0x1F)) return -5;
  /* a stopped counter means no time base: every timeout below would hang */
  uint32_t t0 = ticks();
  for (int i = 0; i < 1000000 && ticks() == t0; i++) {}
  if (ticks() == t0) return -6;

  hw_domain_wake(&CM_PER_L4HS_CLKSTCTRL);
  if (hw_module_enable(&CM_PER_L4HS_CLKCTRL)) return -7;
  return 0;
}

void delay_us(uint32_t us) {
  uint32_t t0 = ticks(), n = us * tick_us;
  while ((uint32_t)(ticks() - t0) < n) {}
}

static int wdt_wait(uint32_t bit) {
  uint32_t t0 = ticks();
  while (WDT_WWPS & bit)
    if ((uint32_t)(ticks() - t0) > tick_hz / 10) return -1;
  return 0;
}

int wdt_start(uint32_t seconds) {
  if ((CLKSEL_WDT1_CLK & 1) != 1) {
    module_disable(&CM_WKUP_WDT1_CLKCTRL);
    CLKSEL_WDT1_CLK = 1; /* 32768 Hz from the PER PLL, not the RC oscillator */
  }
  if (hw_module_enable(&CM_WKUP_WDT1_CLKCTRL)) return -1;
  WDT_WSPR = 0xAAAA;
  if (wdt_wait(WWPS_WSPR)) return -2;
  WDT_WSPR = 0x5555;
  if (wdt_wait(WWPS_WSPR)) return -2;
  WDT_WIRQENCLR = 3;
  WDT_WCLR = 0; /* prescaler off: the counter runs at 32768 Hz */
  if (wdt_wait(WWPS_WCLR)) return -3;
  WDT_WLDR = wdt_load(seconds);
  if (wdt_wait(WWPS_WLDR)) return -3;
  WDT_WCRR = wdt_load(seconds);
  if (wdt_wait(WWPS_WCRR)) return -3;
  WDT_WSPR = 0xBBBB;
  if (wdt_wait(WWPS_WSPR)) return -4;
  WDT_WSPR = 0x4444;
  if (wdt_wait(WWPS_WSPR)) return -4;
  return 0;
}

void wdt_feed(void) {
  static uint32_t n;
  /* a reload is any value different from the last one written (20.4.3.7) */
  if (!(WDT_WWPS & WWPS_WTGR)) WDT_WTGR = ++n;
}

void hw_pinmux_mii(void) {
  static const uint16_t in[] = {CONF_MII1_RX_ER, CONF_MII1_RX_DV, CONF_MII1_TX_CLK,
                                CONF_MII1_RX_CLK, CONF_MII1_RXD3, CONF_MII1_RXD2,
                                CONF_MII1_RXD1, CONF_MII1_RXD0};
  static const uint16_t out[] = {CONF_MII1_TX_EN, CONF_MII1_TXD3, CONF_MII1_TXD2,
                                 CONF_MII1_TXD1, CONF_MII1_TXD0};
  /* mode 0 is the MII function on these pads; pulldowns as Linux sets them */
  for (unsigned i = 0; i < sizeof in / sizeof in[0]; i++) CTRL_CONF(in[i]) = PAD_RXACTIVE;
  for (unsigned i = 0; i < sizeof out / sizeof out[0]; i++) CTRL_CONF(out[i]) = 0;
  CTRL_CONF(CONF_MDIO) = PAD_RXACTIVE | PAD_PULLUP;
  CTRL_CONF(CONF_MDC) = PAD_PULLUP;
  CTRL_GMII_SEL = CTRL_GMII_SEL & ~3u; /* port 1 GMII/MII */
}

void hw_mac_id(uint32_t* lo, uint32_t* hi) {
  *lo = CTRL_MAC_ID0_LO;
  *hi = CTRL_MAC_ID0_HI;
}

void hw_warm_reset(void) {
  PRM_RSTCTRL = RST_GLOBAL_WARM_SW;
  for (;;) {}
}
