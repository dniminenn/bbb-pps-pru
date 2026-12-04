// SPDX-License-Identifier: MIT-0
#include "ds3231.h"
#include "i2c.h"
#include "nmea.h"

#define ADDR 0x68

/* w[0] is the register, the bytes to write follow it; r gets what is read */
static struct { uint8_t w[9], r[8], err; } b;
static int bus_err = -100;

enum { J_NONE, J_RD_CS, J_WR_CTL, J_WR_ST, J_TEMP, J_TIME_RD, J_TIME_WR };
static struct rtc_stats st;
static uint8_t job, want_cs, want_temp, want_time_rd, want_time_wr, clear_osf;
static uint8_t ctl, status, osf, wrote_once;
static uint32_t secs, temp_age, since_write, job_sec;

static uint8_t bcd2bin(uint8_t v) { return (uint8_t)((v >> 4) * 10 + (v & 0x0F)); }
static uint8_t bin2bcd(int v) { return (uint8_t)(((v / 10) << 4) | (v % 10)); }

int rtc_init(void) {
  bus_err = i2c_init();
  want_cs = 1;
  temp_age = 1000;
  return bus_err;
}

const struct rtc_stats* rtc_get_stats(void) { return &st; }

static void start(uint8_t j, uint8_t reg, int wn, int rn) {
  job = j;
  b.w[0] = reg;
  if (rn ? i2c_read(ADDR, reg, b.r, rn) : i2c_write(ADDR, reg, b.w + 1, wn)) job = J_NONE;
}

static void finish(void) {
  uint8_t j = job;
  job = J_NONE;
  if (b.err) {
    st.errors++;
    if (j == J_RD_CS) st.present = 0;
    return;
  }
  switch (j) {
    case J_RD_CS:
      ctl = b.r[0]; status = b.r[1];
      osf = (status & 0x80) != 0;
      st.present = 1;
      if (ctl & 0x80) { /* keep the oscillator running on battery */
        b.w[1] = ctl & 0x7F;
        start(J_WR_CTL, 0x0E, 1, 0);
        break;
      }
      /* fall through */
    case J_WR_CTL: {
      uint8_t want = (uint8_t)(status | 0x08); /* 32 kHz output on */
      if (clear_osf) want &= 0x7F;
      if (want != status) {
        b.w[1] = want;
        status = want;
        start(J_WR_ST, 0x0F, 1, 0);
      }
      break;
    }
    case J_WR_ST:
      if (clear_osf) { clear_osf = 0; osf = 0; }
      break;
    case J_TEMP:
      st.temp_q4 = (int16_t)((int8_t)b.r[0] * 4 + (b.r[1] >> 6));
      temp_age = 0;
      break;
    case J_TIME_RD: {
      int sec = bcd2bin(b.r[0] & 0x7F), min = bcd2bin(b.r[1] & 0x7F);
      int hour = (b.r[2] & 0x40)
                     ? bcd2bin(b.r[2] & 0x1F) % 12 + ((b.r[2] & 0x20) ? 12 : 0)
                     : bcd2bin(b.r[2] & 0x3F);
      int date = bcd2bin(b.r[4] & 0x3F), month = bcd2bin(b.r[5] & 0x1F);
      int year = 2000 + bcd2bin(b.r[6]) + ((b.r[5] & 0x80) ? 100 : 0);
      int ok = !osf && month >= 1 && month <= 12 && date >= 1 && date <= 31;
      if (ok)
        st.offset_s = (int32_t)(civil_to_ntp(year, month, date, hour, min, sec) - job_sec);
      /* set it when it was never set this boot, is off, or once a day */
      if (!ok || st.offset_s != 0 || !wrote_once || since_write >= 86400)
        want_time_wr = 1;
      break;
    }
    case J_TIME_WR:
      wrote_once = 1;
      since_write = 0;
      st.offset_s = 0;
      st.writes++;
      clear_osf = 1;
      want_cs = 1;
      break;
    default:
      break;
  }
}

void rtc_step(void) {
  if (bus_err) return;
  if (job != J_NONE) {
    /* only a transfer of ours: the table store shares the bus */
    int done = i2c_poll();
    if (done) { b.err = done < 0; finish(); }
    return;
  }
  if (i2c_busy()) return;
  if (want_cs) { want_cs = 0; start(J_RD_CS, 0x0E, 0, 2); }
  else if (want_temp && st.present) { want_temp = 0; start(J_TEMP, 0x11, 0, 2); }
}

void rtc_second(void) {
  secs++;
  since_write++;
  if (temp_age < 100000) temp_age++;
  st.temp_fresh = st.present && temp_age < 5;
  /* the chip retunes itself when this changes, so follow it closely */
  if (st.present) want_temp = 1;
  else if (secs % 10 == 0) want_cs = 1;
  if (secs % 60 == 30) want_time_rd = 1;
}

void rtc_mid(uint32_t sec) {
  if (!want_time_rd || !st.present || job != J_NONE || i2c_busy()) return;
  want_time_rd = 0;
  job_sec = sec;
  start(J_TIME_RD, 0x00, 0, 7);
}

void rtc_pps(uint32_t sec) {
  if (!want_time_wr || !st.present || job != J_NONE || i2c_busy()) return;
  want_time_wr = 0;
  int y, mo, d, h, mi, s, wd;
  ntp_to_civil(sec, &y, &mo, &d, &h, &mi, &s, &wd);
  b.w[1] = bin2bcd(s);
  b.w[2] = bin2bcd(mi);
  b.w[3] = bin2bcd(h); /* 24-hour mode */
  b.w[4] = (uint8_t)(wd + 1);
  b.w[5] = bin2bcd(d);
  b.w[6] = (uint8_t)(bin2bcd(mo) | (y >= 2100 ? 0x80 : 0));
  b.w[7] = bin2bcd(y % 100);
  start(J_TIME_WR, 0x00, 7, 0);
}
