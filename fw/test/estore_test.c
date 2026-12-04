// SPDX-License-Identifier: MIT-0
// Host test of the table's EEPROM format and store, against a model of the chip.
#include "../estore.h"
#include "../i2c.h"
#include "../tblpack.h"
#include "../tcxo.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

/* eight 256-byte blocks, 16-byte pages; busy for a few transfers after a write */
static uint8_t ee[8][256];
static int absent, pend, result, busy_left, busy_after = 3, stuck, writes, reads, low_page_writes;

int i2c_init(void) { return 0; }
int i2c_busy(void) { return pend; }

static int answer(uint8_t dev) {
  if (absent || dev < 0x50 || dev > 0x57) return 0;
  if (stuck) return 0;
  if (busy_left > 0) { busy_left--; return 0; }
  return 1;
}

int i2c_write(uint8_t dev, uint8_t reg, const uint8_t* p, int n) {
  if (pend || n < 0 || n > I2C_MAX) return -1;
  pend = 1;
  if (!answer(dev)) { result = -I2C_E_NACK; return 0; }
  if (reg < 16) low_page_writes++;
  /* a write wraps inside its page */
  for (int i = 0; i < n; i++) ee[dev - 0x50][(reg & 0xF0) | ((reg + i) & 0x0F)] = p[i];
  busy_left = busy_after;
  writes++;
  result = 1;
  return 0;
}

int i2c_read(uint8_t dev, uint8_t reg, uint8_t* p, int n) {
  if (pend || n < 1 || n > I2C_MAX) return -1;
  pend = 1;
  if (!answer(dev)) { result = -I2C_E_NACK; return 0; }
  /* a read runs on into the next block */
  for (int i = 0; i < n; i++) p[i] = ee[(dev - 0x50 + (reg + i) / 256) & 7][(reg + i) & 0xFF];
  reads++;
  result = 1;
  return 0;
}

int i2c_poll(void) {
  if (!pend) return 0;
  pend = 0;
  return result;
}

static void run(int seconds) {
  for (int s = 0; s < seconds; s++) {
    for (int i = 0; i < 3000; i++) store_step();
    store_second();
  }
}

static struct tcxo_table* tb;

/* a restart: the table in RAM is gone */
static void wipe(void) {
  memset(tb, 0, sizeof *tb);
  tcxo_init();
  pend = 0; /* and so is any transfer under way */
}

/* both edges of each quarter degree, all different */
static void learn(int first, int count, int salt) {
  for (int i = first; i < first + count; i++) {
    tb->hi[i] = (int16_t)(300 + i * 3 + salt);
    tb->lo[i] = (int16_t)(-200 - i * 5 - salt);
    tb->hi_n[i] = (uint8_t)(1 + (i + salt) % 7);
    tb->lo_n[i] = (uint8_t)(2 + (i + salt) % 5);
  }
}

static int slot_blank(int s) {
  for (int b = s * 4; b < s * 4 + 4; b++)
    for (int i = 0; i < 256; i++)
      if (ee[b][i] != 0xFF) return 0;
  return 1;
}

static void test_pack(void) {
  static struct tcxo_table a, b;
  static uint8_t img[TP_SLOT_BYTES];
  uint32_t seq;
  int len;
  memset(&a, 0, sizeof a);
  assert(tp_pack(&a, 7, img) == TP_HDR + TP_FIXED);
  assert(tp_header(img, &seq, &len) && seq == 7 && len == TP_HDR + TP_FIXED);
  memset(&b, 0x55, sizeof b);
  assert(tp_unpack(img, TP_SLOT_BYTES, &b) == 0 && memcmp(&a, &b, sizeof a) == 0);

  tb = &a;
  learn(250, 40, 0);
  a.hi[250] = -32768; a.lo[289] = 32767; a.hi_n[260] = 255; a.lo_n[260] = 0;
  a.m_xr = -123456789012345; a.m_rr = 0x123456789ABCDEF; a.global_ppt = -361898; a.global_n = 4000000000u;
  len = tp_pack(&a, 0xFFFFFFFF, img);
  assert(len == TP_HDR + TP_FIXED + 40 * TP_BIN);
  memset(&b, 0x55, sizeof b);
  assert(tp_unpack(img, len, &b) == 0 && memcmp(&a, &b, sizeof a) == 0);
  /* damage anywhere is seen, and the table is left alone */
  for (int i = 0; i < len; i++) {
    img[i] ^= 0x10;
    memset(&b, 0x55, sizeof b);
    assert(tp_unpack(img, len, &b) == -1 && ((uint8_t*)&b)[0] == 0x55 && b.global_n == 0x55555555);
    img[i] ^= 0x10;
  }
  assert(tp_unpack(img, len - 1, &b) == -1);
  assert(tp_unpack(img, TP_HDR, &b) == -1);

  /* more learned than fits: the run with the most learning is kept */
  memset(&a, 0, sizeof a);
  a.hi[10] = 5; a.hi_n[10] = 1; /* a stray far below */
  for (int i = 200; i < 200 + TP_MAX_BINS + 20; i++) { a.lo[i] = (int16_t)i; a.lo_n[i] = (uint8_t)(i < 230 ? 1 : 9); }
  len = tp_pack(&a, 1, img);
  assert(len == TP_HDR + TP_FIXED + TP_MAX_BINS * TP_BIN && len <= TP_SLOT_BYTES);
  assert(tp_unpack(img, len, &b) == 0);
  assert(b.hi_n[10] == 0 && b.lo_n[200] == 0 && b.lo_n[219] == 0);
  assert(b.lo_n[220] == 1 && b.lo[220] == 220 && b.lo_n[220 + TP_MAX_BINS - 1] == 9 && b.lo[220 + TP_MAX_BINS - 1] == 220 + TP_MAX_BINS - 1);
  /* the whole range learned: still a legal copy */
  for (int i = 0; i < TCXO_BINS; i++) { a.hi_n[i] = 3; a.lo_n[i] = 3; }
  len = tp_pack(&a, 1, img);
  assert(len <= TP_SLOT_BYTES && tp_unpack(img, len, &b) == 0);
  /* a header that claims too much is refused */
  img[10] = (uint8_t)(TP_MAX_BINS + 1);
  assert(!tp_header(img, &seq, &len));
  img[8] = 0xF0; img[9] = 0x01; img[10] = 10; /* runs off the end of the table */
  assert(!tp_header(img, &seq, &len));
}

static void test_store(void) {
  static struct tcxo_table one, two;
  const struct store_stats* st = store_get_stats();
  tb = tcxo_get_table();
  memset(ee, 0xFF, sizeof ee);
  ee[4][0] = 0x00; /* as found on the board */

  /* a blank chip: nothing to load, nothing saved until something is learned */
  wipe();
  store_init();
  assert(st->busy);
  run(1);
  assert(st->ready && !st->loaded && !st->busy && st->seq == 0 && reads == 2 && writes == 0);
  store_request();
  run(2);
  assert(writes == 0 && st->saves == 0);

  /* the first save goes to the first copy, and never to a block's first page */
  learn(240, 30, 0);
  /* weights above the prior, or loading puts the prior back */
  tb->m_xr = 333000000000; tb->m_rr = 987000000000; tb->global_ppt = -361898; tb->global_n = 400;
  memcpy(&one, tb, sizeof one);
  store_request();
  run(3);
  assert(st->saves == 1 && st->seq == 1 && st->errors == 0 && !st->busy);
  assert(st->bytes == TP_HDR + TP_FIXED + 30 * TP_BIN);
  assert(!slot_blank(0) && low_page_writes == 0);
  for (int b = 0; b < 8; b++)
    for (int i = 0; i < 16; i++) assert(ee[b][i] == (b == 4 && i == 0 ? 0x00 : 0xFF));
  for (int b = 4; b < 8; b++)
    for (int i = 16; i < 256; i++) assert(ee[b][i] == 0xFF);

  /* a restart finds it, both edges of every quarter degree as they were */
  wipe();
  assert(tb->global_n == 0 && tb->hi_n[250] == 0);
  store_init();
  run(1);
  assert(st->loaded && st->seq == 1 && memcmp(tb, &one, sizeof one) == 0);
  assert(tb->hi[250] != tb->lo[250] && tb->hi_n[250] && tb->lo_n[250]);

  /* nothing new: no write, on request or after an hour */
  int w = writes;
  store_request();
  run(STORE_PERIOD_S + 5);
  assert(writes == w);
  /* a little new: not worth a write by itself after an hour, but saved on request */
  tb->global_n += STORE_MIN_NEW - 1;
  run(STORE_PERIOD_S + 5);
  assert(writes == w);
  /* enough new: saved by itself, to the other copy */
  learn(236, 40, 3);
  tb->global_n += 1;
  memcpy(&two, tb, sizeof two);
  run(STORE_PERIOD_S + 5);
  assert(st->saves == 1 && st->seq == 2 && writes > w && !slot_blank(1) && low_page_writes == 0);
  wipe();
  store_init();
  run(1);
  assert(st->loaded && st->seq == 2 && memcmp(tb, &two, sizeof two) == 0);

  /* power lost at every point of the next save: the copy before it is found */
  int newer = 0, older = 0;
  for (int cut = 0; cut < 40; cut++) {
    static uint8_t keep[8][256];
    memcpy(keep, ee, sizeof ee);
    wipe();
    store_init();
    run(1);
    assert(st->loaded && st->seq == 2);
    learn(230, 50, 9 + cut);
    tb->global_n += 50;
    store_request();
    store_second();
    w = writes;
    for (int i = 0; i < 200000 && writes < w + cut && st->busy; i++) store_step();
    wipe();
    store_init();
    run(1);
    assert(st->loaded);
    /* whole and new once its last page is written, whole and old before that */
    if (st->seq == 3) { assert(tb->hi[230] == 300 + 230 * 3 + 9 + cut && tb->lo_n[279]); newer++; }
    else { assert(st->seq == 2 && memcmp(tb, &two, sizeof two) == 0); older++; }
    memcpy(ee, keep, sizeof ee);
  }
  assert(older >= 20 && newer >= 5);

  /* the newest copy damaged: the older one is used, and the next save replaces the bad one */
  wipe();
  store_init();
  run(1);
  assert(st->seq == 2);
  ee[5][20] ^= 0x01;
  wipe();
  store_init();
  run(1);
  assert(st->loaded && st->seq == 1 && st->errors == 1 && memcmp(tb, &one, sizeof one) == 0);
  tb->global_n += 10;
  memcpy(&two, tb, sizeof two);
  store_request();
  run(3);
  assert(st->saves == 1 && st->seq == 2);
  wipe();
  store_init();
  run(1);
  assert(st->loaded && st->seq == 2 && st->errors == 0 && memcmp(tb, &two, sizeof two) == 0);

  /* the chip stops answering during a save: given up, the older copy stays */
  tb->global_n += 10;
  store_request();
  store_second();
  for (int i = 0; i < 40; i++) store_step();
  stuck = 1;
  run(15);
  assert(!st->busy && st->errors == 1 && st->saves == 0);
  stuck = 0;
  wipe();
  store_init();
  run(1);
  assert(st->loaded && st->seq == 2 && memcmp(tb, &two, sizeof two) == 0);

  /* a slow chip is waited for */
  busy_after = 60;
  tb->global_n += 10;
  store_request();
  run(4);
  assert(st->saves == 1 && st->seq == 3 && st->errors == 0);
  busy_after = 3;

  /* no chip: off, and nothing is tried again */
  absent = 1;
  wipe();
  store_init();
  run(2);
  assert(!st->ready && !st->loaded && !st->busy);
  w = writes;
  tb->global_n = 5000;
  store_request();
  run(3);
  assert(writes == w && st->saves == 0);
  absent = 0;
}

int main(void) {
  setvbuf(stdout, NULL, _IONBF, 0);
  test_pack();
  test_store();
  printf("estore: %d page writes, %d reads\n", writes, reads);
  puts("estore tests passed");
  return 0;
}
