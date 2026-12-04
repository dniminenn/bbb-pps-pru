// SPDX-License-Identifier: MIT-0
#include "tblpack.h"
#include "lib.h"

#define MAGIC 0x31454254u /* "TBE1" */

/* header: magic 4, seq 4, first bin 2, bins 2, CRC-32 4 of all but itself */
static void put(uint8_t* p, uint64_t v, int n) {
  for (int i = 0; i < n; i++) p[i] = (uint8_t)(v >> (8 * i));
}

static uint64_t get(const uint8_t* p, int n) {
  uint64_t v = 0;
  for (int i = 0; i < n; i++) v |= (uint64_t)p[i] << (8 * i);
  return v;
}

static uint32_t crc(uint32_t c, const uint8_t* p, int n) {
  while (n--) {
    c ^= *p++;
    for (int i = 0; i < 8; i++) c = (c >> 1) ^ (0xEDB88320u & -(c & 1));
  }
  return c;
}

static uint32_t img_crc(const uint8_t* img, int len) {
  return ~crc(crc(0xFFFFFFFFu, img, 12), img + TP_HDR, len - TP_HDR);
}

int tp_pack(const struct tcxo_table* t, uint32_t seq, uint8_t* img) {
  int lo = TCXO_BINS, hi = -1;
  for (int i = 0; i < TCXO_BINS; i++)
    if (t->hi_n[i] || t->lo_n[i]) {
      if (lo == TCXO_BINS) lo = i;
      hi = i;
    }
  int first = 0, count = 0;
  if (hi >= 0) {
    first = lo;
    count = hi - lo + 1;
    if (count > TP_MAX_BINS) {
      /* the window with the most learning in it */
      uint32_t sum = 0, best = 0;
      count = TP_MAX_BINS;
      for (int i = lo; i <= hi; i++) {
        sum += (uint32_t)t->hi_n[i] + t->lo_n[i];
        if (i - lo >= count) sum -= (uint32_t)t->hi_n[i - count] + t->lo_n[i - count];
        if (i - lo >= count - 1 && sum > best) { best = sum; first = i - count + 1; }
      }
    }
  }
  int len = TP_HDR + TP_FIXED + count * TP_BIN;
  memset(img, 0xFF, TP_SLOT_BYTES);
  put(img, MAGIC, 4);
  put(img + 4, seq, 4);
  put(img + 8, (uint32_t)first, 2);
  put(img + 10, (uint32_t)count, 2);
  uint8_t* p = img + TP_HDR;
  put(p, (uint64_t)t->m_xr, 8);
  put(p + 8, (uint64_t)t->m_rr, 8);
  put(p + 16, (uint32_t)t->global_ppt, 4);
  put(p + 20, t->global_n, 4);
  p += TP_FIXED;
  for (int i = first; i < first + count; i++, p += TP_BIN) {
    put(p, (uint16_t)t->hi[i], 2);
    put(p + 2, (uint16_t)t->lo[i], 2);
    p[4] = t->hi_n[i];
    p[5] = t->lo_n[i];
  }
  put(img + 12, img_crc(img, len), 4);
  return len;
}

int tp_header(const uint8_t* hdr, uint32_t* seq, int* len) {
  uint32_t first = (uint32_t)get(hdr + 8, 2), count = (uint32_t)get(hdr + 10, 2);
  if (get(hdr, 4) != MAGIC || count > TP_MAX_BINS || first + count > TCXO_BINS) return 0;
  *seq = (uint32_t)get(hdr + 4, 4);
  *len = TP_HDR + TP_FIXED + (int)count * TP_BIN;
  return 1;
}

int tp_unpack(const uint8_t* img, int len, struct tcxo_table* t) {
  uint32_t seq;
  int want;
  if (len < TP_HDR + TP_FIXED || !tp_header(img, &seq, &want) || want > len) return -1;
  if (get(img + 12, 4) != img_crc(img, want)) return -1;
  int first = (int)get(img + 8, 2), count = (int)get(img + 10, 2);
  const uint8_t* p = img + TP_HDR;
  memset(t, 0, sizeof *t);
  t->m_xr = (int64_t)get(p, 8);
  t->m_rr = (int64_t)get(p + 8, 8);
  t->global_ppt = (int32_t)get(p + 16, 4);
  t->global_n = (uint32_t)get(p + 20, 4);
  p += TP_FIXED;
  for (int i = first; i < first + count; i++, p += TP_BIN) {
    t->hi[i] = (int16_t)get(p, 2);
    t->lo[i] = (int16_t)get(p + 2, 2);
    t->hi_n[i] = p[4];
    t->lo_n[i] = p[5];
  }
  return 0;
}
