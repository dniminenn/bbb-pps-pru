// SPDX-License-Identifier: MIT-0
#include "uart.h"
#include "hw.h"

/* UART4 (19.5.1), 48 MHz functional clock */
#define UART4 0x481A8000u
#define U(off) REG(UART4 + (off))
#define U_RHR U(0x00) /* DLL while LCR bit 7 is set */
#define U_IER U(0x04) /* DLH while LCR bit 7 is set */
#define U_FCR U(0x08)
#define U_LCR U(0x0C)
#define U_LSR U(0x14)
#define U_MDR1 U(0x20)
#define U_SYSC U(0x54)
#define U_SYSS U(0x58)
#define CM_PER_UART4_CLKCTRL REG(CM_PER + 0x078)
#define CONF_GPMC_WAIT0 0x870 /* P9_11, mode 6: uart4_rxd */
#define CONF_GPMC_WPN 0x874   /* P9_13, mode 6: uart4_txd */
#define PAD_PULL_OFF BIT(3)
#define LSR_DR BIT(0)
#define LSR_OE BIT(1)
#define LSR_ERR (BIT(2) | BIT(3))
#define LSR_TEMT BIT(6)

uint32_t uart_overruns, uart_errors;

int uart_init(uint32_t baud) {
  if (hw_module_enable(&CM_PER_UART4_CLKCTRL)) return -1;
  CTRL_CONF(CONF_GPMC_WAIT0) = PAD_RXACTIVE | PAD_PULL_OFF | 6u;
  CTRL_CONF(CONF_GPMC_WPN) = PAD_PULL_OFF | 6u;
  U_SYSC = BIT(1);
  uint32_t t0 = ticks();
  while (!(U_SYSS & 1))
    if ((uint32_t)(ticks() - t0) > tick_hz / 100) return -2;
  U_SYSC = BIT(3); /* no idle */
  U_MDR1 = 7;      /* off while the divisor changes */
  uint32_t div = (3000000u + baud / 2) / baud;
  U_LCR = 0x83;
  U_RHR = div & 0xFF;
  U_IER = div >> 8;
  U_LCR = 0x03;
  U_IER = 0;
  U_FCR = 0x07; /* FIFOs on and emptied */
  U_MDR1 = 0;   /* 16x */
  return 0;
}

void uart_tx(const uint8_t* p, int n) {
  if (!(U_LSR & LSR_TEMT)) return;
  for (int i = 0; i < n && i < 64; i++) U_RHR = p[i];
}

int uart_rx(uint8_t* c) {
  uint32_t lsr = U_LSR;
  if (lsr & LSR_OE) uart_overruns++;
  if (!(lsr & LSR_DR)) return 0;
  if (lsr & LSR_ERR) uart_errors++;
  *c = (uint8_t)U_RHR;
  return 1;
}
