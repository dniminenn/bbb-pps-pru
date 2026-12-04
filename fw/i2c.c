// SPDX-License-Identifier: MIT-0
#include "i2c.h"
#include "hw.h"
#include "lib.h"

/* I2C2 (21.4.1), 48 MHz functional clock (21.2.2) */
#define I2C2 0x4819C000u
#define I(off) REG(I2C2 + (off))
#define I_SYSC I(0x10)
#define I_STAT_RAW I(0x24)
#define I_STAT I(0x28) /* a 1 clears the flag */
#define I_IRQENABLE_SET I(0x2C)
#define I_IRQENABLE_CLR I(0x30)
#define I_SYSS I(0x90)
#define I_BUF I(0x94)
#define I_CNT I(0x98)
#define I_DATA I(0x9C)
#define I_CON I(0xA4)
#define I_SA I(0xAC)
#define I_PSC I(0xB0)
#define I_SCLL I(0xB4)
#define I_SCLH I(0xB8)
#ifndef CM_PER_I2C2_CLKCTRL
#define CM_PER_I2C2_CLKCTRL REG(CM_PER + 0x044)
#endif
#ifndef CONF_UART1_CTSN
#define CONF_UART1_CTSN 0x978u /* P9_20, mode 3: i2c2_sda */
#endif
#ifndef CONF_UART1_RTSN
#define CONF_UART1_RTSN 0x97Cu /* P9_19, mode 3: i2c2_scl */
#endif
#define ST_AL BIT(0)
#define ST_NACK BIT(1)
#define ST_ARDY BIT(2)
#define ST_RRDY BIT(3)
#define ST_XRDY BIT(4)
#define ST_BB BIT(12)
#define ST_ALL 0x6FFFu /* every flag but BB, which is read-only */
/* enabled only so I_STAT acknowledges them as Linux does; the CPU takes no interrupt */
#define ST_USED (ST_AL | ST_NACK | ST_ARDY | ST_RRDY | ST_XRDY)
#define CON_EN BIT(15)
#define CON_MST BIT(10)
#define CON_TRX BIT(9)
#define CON_STP BIT(1)
#define CON_STT BIT(0)
#define BUF_RXFIFO_CLR BIT(14)
#define BUF_TXFIFO_CLR BIT(6)
#define SYSC_SRST BIT(1)
#define SYSC_NO_IDLE (1u << 3)
#define SYSS_RDONE BIT(0)
/* ICLK 4 MHz; SCL low (SCLL + 7) and high (SCLH + 5) ICLKs: 100 kHz, as Linux sets it */
#define PSC 11
#define SCLL 13
#define SCLH 15

enum { S_IDLE, S_FREE, S_WRITE, S_READ };
static struct {
  uint8_t state, dev, wn, wi, rn, ri;
  uint8_t w[1 + I2C_MAX];
  uint8_t* r;
  uint32_t t0; /* when the transfer last moved */
} x;
static int ready;

static int wait_rdone(void) {
  uint32_t t0 = ticks();
  while (!(I_SYSS & SYSS_RDONE))
    if ((uint32_t)(ticks() - t0) > tick_hz / 100) return -1;
  return 0;
}

int i2c_init(void) {
  if (hw_module_enable(&CM_PER_I2C2_CLKCTRL)) return -1;
  CTRL_CONF(CONF_UART1_CTSN) = PAD_RXACTIVE | PAD_PULLUP | 3u;
  CTRL_CONF(CONF_UART1_RTSN) = PAD_RXACTIVE | PAD_PULLUP | 3u;
  I_CON = 0;
  I_SYSC = SYSC_SRST;
  I_CON = CON_EN; /* the reset is done only once the module is enabled */
  if (wait_rdone()) return -2;
  I_SYSC = SYSC_NO_IDLE;
  I_CON = 0; /* the dividers change only while it is disabled */
  I_PSC = PSC;
  I_SCLL = SCLL;
  I_SCLH = SCLH;
  I_CON = CON_EN;
  if (wait_rdone()) return -3;
  I_IRQENABLE_CLR = ST_ALL;
  I_IRQENABLE_SET = ST_USED;
  ready = 1;
  return 0;
}

static int begin(uint8_t dev, uint8_t reg, int wn, uint8_t* r, int rn) {
  x.dev = dev;
  x.w[0] = reg;
  x.wn = (uint8_t)(1 + wn);
  x.wi = 0;
  x.r = r;
  x.rn = (uint8_t)rn;
  x.ri = 0;
  x.state = S_FREE;
  x.t0 = ticks();
  return 0;
}

int i2c_write(uint8_t dev, uint8_t reg, const uint8_t* p, int n) {
  if (!ready || x.state != S_IDLE || n < 0 || n > I2C_MAX) return -1;
  memcpy(x.w + 1, p, (size_t)n);
  return begin(dev, reg, n, 0, 0);
}

int i2c_read(uint8_t dev, uint8_t reg, uint8_t* p, int n) {
  if (!ready || x.state != S_IDLE || n < 1 || n > I2C_MAX) return -1;
  return begin(dev, reg, 0, p, n);
}

int i2c_busy(void) { return x.state != S_IDLE; }

/* One message, as Linux sends it: the FIFO threshold is its whole length. */
static void msg(int rx, int len, int stop) {
  I_BUF = (rx ? (uint32_t)(len - 1) << 8 : (uint32_t)(len - 1)) | BUF_RXFIFO_CLR | BUF_TXFIFO_CLR;
  I_SA = x.dev;
  I_CNT = (uint32_t)len;
  I_CON = CON_EN | CON_MST | CON_STT | (rx ? 0 : CON_TRX) | (stop ? CON_STP : 0);
  x.state = rx ? S_READ : S_WRITE;
  x.t0 = ticks();
}

static int end(int r) {
  x.state = S_IDLE;
  return r;
}

/* Nothing moved for too long: disabling the module drops the transfer. */
static int stalled(int e) {
  if ((uint32_t)(ticks() - x.t0) <= tick_hz / 100) return 0;
  I_CON = 0;
  I_CON = CON_EN;
  return end(-e);
}

int i2c_poll(void) {
  if (x.state == S_IDLE) return 0;
  if (x.state == S_FREE) {
    if (!(I_SYSS & SYSS_RDONE) || (I_STAT_RAW & ST_BB)) return stalled(I2C_E_BUSY);
    I_STAT = ST_ALL;
    msg(0, x.wn, x.rn == 0);
    return 0;
  }
  /* bounded: each pass below ends the transfer or empties a flag it serves */
  for (int i = 0; i < 4; i++) {
    uint32_t s = I_STAT_RAW & ST_USED & ~(x.state == S_READ ? ST_XRDY : ST_RRDY);
    if (!s) break;
    if (s & (ST_NACK | ST_AL)) {
      I_STAT = ST_ALL;
      if (s & ST_NACK) {
        I_CON |= CON_STP; /* the module left master mode; this frees the bus */
        return end(-I2C_E_NACK);
      }
      return end(-I2C_E_LOST);
    }
    if (s & ST_ARDY) {
      I_STAT = ST_ARDY;
      I_STAT = ST_ARDY | ST_RRDY | ST_XRDY; /* twice, as Linux does */
      if (x.state == S_READ || !x.rn) return end(1);
      msg(1, x.rn, 1); /* the repeated start */
      return 0;
    }
    if (s & ST_RRDY) {
      while (x.ri < x.rn) x.r[x.ri++] = (uint8_t)I_DATA;
      I_STAT = ST_RRDY;
    } else {
      while (x.wi < x.wn) I_DATA = x.w[x.wi++];
      I_STAT = ST_XRDY;
    }
    x.t0 = ticks();
  }
  return stalled(I2C_E_TIMEOUT);
}
