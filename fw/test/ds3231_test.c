// SPDX-License-Identifier: MIT-0
// Host test for the DS3231 jobs taken from esp32-ntp, on a fake chip behind i2c.h.
#include "ds3231.h"
#include "i2c.h"
#include "nmea.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

/* the chip: registers 0x00..0x12; a transfer ends POLLS calls after it starts */
#define POLLS 3
static uint8_t chip[0x13];
static int absent, busy, result, xfers;
static uint8_t* rd;
static uint8_t rd_reg, rd_n;

int i2c_init(void) { return 0; }
int i2c_busy(void) { return busy != 0; }

int i2c_write(uint8_t dev, uint8_t reg, const uint8_t* p, int n) {
  if (busy || dev != 0x68 || n > I2C_MAX) return -1;
  busy = POLLS;
  rd = 0;
  result = absent ? -I2C_E_NACK : 1;
  if (!absent) memcpy(chip + reg, p, (size_t)n);
  xfers++;
  return 0;
}

int i2c_read(uint8_t dev, uint8_t reg, uint8_t* p, int n) {
  if (busy || dev != 0x68 || n < 1 || n > I2C_MAX) return -1;
  busy = POLLS;
  rd = p;
  rd_reg = reg;
  rd_n = (uint8_t)n;
  result = absent ? -I2C_E_NACK : 1;
  xfers++;
  return 0;
}

int i2c_poll(void) {
  if (!busy || --busy) return 0;
  if (rd && result == 1) memcpy(rd, chip + rd_reg, rd_n);
  return result;
}

static void steps(int n) {
  for (int i = 0; i < n; i++) rtc_step();
}

static uint8_t bcd(int v) { return (uint8_t)(((v / 10) << 4) | (v % 10)); }

int main(void) {
  const struct rtc_stats* st = rtc_get_stats();
  /* a chip fresh from a battery change: oscillator stop flagged, battery
   * oscillator off, 32 kHz output off */
  chip[0x0E] = 0x9C;
  chip[0x0F] = 0x80;
  chip[0x11] = 0x19;
  chip[0x12] = 0x40;
  assert(rtc_init() == 0);
  steps(40);
  assert(st->present && chip[0x0E] == 0x1C && chip[0x0F] == 0x88);
  rtc_second();
  steps(20);
  assert(st->temp_q4 == 25 * 4 + 1);
  rtc_second();
  assert(st->temp_fresh);
  /* the time is read at mid-second; flagged as stopped, so it is set */
  uint32_t sec = civil_to_ntp(2026, 12, 4, 12, 34, 56);
  for (int i = 0; i < 30; i++) { rtc_second(); steps(20); }
  rtc_mid(sec);
  steps(20);
  rtc_pps(sec + 1);
  steps(60);
  assert(st->writes == 1 && st->offset_s == 0);
  assert(chip[0] == bcd(57) && chip[1] == bcd(34) && chip[2] == bcd(12) && chip[3] == 6);
  assert(chip[4] == bcd(4) && chip[5] == bcd(12) && chip[6] == bcd(26));
  assert(chip[0x0F] == 0x08); /* the stop flag cleared once the time was good */
  /* a minute later the chip reads a second ahead: it is set again */
  chip[0] = bcd(58);
  for (int i = 0; i < 60; i++) { rtc_second(); steps(20); }
  rtc_mid(sec + 1);
  steps(20);
  assert(st->offset_s == 1);
  /* a call while the bus is in use starts nothing */
  int x = xfers;
  rtc_second();
  rtc_step();
  rtc_pps(sec + 62);
  assert(xfers == x + 1);
  steps(20);
  rtc_pps(sec + 62);
  steps(60);
  assert(st->writes == 2 && chip[0] == bcd(58) && chip[1] == bcd(35));
  /* gone from the bus: errors counted, the temperature goes stale */
  absent = 1;
  uint32_t e = st->errors;
  for (int i = 0; i < 10; i++) { rtc_second(); steps(20); }
  assert(st->errors >= e + 9 && !st->temp_fresh);
  absent = 0;
  for (int i = 0; i < 2; i++) { rtc_second(); steps(20); }
  assert(st->temp_fresh);
  /* absent from the start: looked for again every 10 s */
  absent = 1;
  chip[0x0F] = 0x80;
  rtc_init();
  steps(20);
  assert(!st->present);
  x = xfers;
  for (int i = 0; i < 20; i++) { rtc_second(); steps(20); }
  assert(!st->present && xfers == x + 2);
  absent = 0;
  for (int i = 0; i < 10; i++) { rtc_second(); steps(20); }
  assert(st->present && (chip[0x0F] & 0x08)); /* 32 kHz output on */
  printf("ds3231: %u writes, %u errors, %d transfers\n", st->writes, st->errors, xfers);
  puts("ds3231 tests passed");
  return 0;
}
