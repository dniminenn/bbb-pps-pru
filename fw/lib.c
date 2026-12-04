// SPDX-License-Identifier: MIT-0
// The few library routines the compiler and the rest of the firmware need.
#include "lib.h"

#if !__STDC_HOSTED__
void* memcpy(void* d, const void* s, size_t n) {
  uint8_t* a = d;
  const uint8_t* b = s;
  while (n--) *a++ = *b++;
  return d;
}

void* memset(void* d, int c, size_t n) {
  uint8_t* a = d;
  while (n--) *a++ = (uint8_t)c;
  return d;
}

int memcmp(const void* x, const void* y, size_t n) {
  const uint8_t* a = x;
  const uint8_t* b = y;
  for (; n--; a++, b++)
    if (*a != *b) return *a - *b;
  return 0;
}

/* the names clang uses for its own copies on an EABI target */
void __aeabi_memcpy(void* d, const void* s, size_t n) { memcpy(d, s, n); }
void __aeabi_memcpy4(void* d, const void* s, size_t n) { memcpy(d, s, n); }
void __aeabi_memcpy8(void* d, const void* s, size_t n) { memcpy(d, s, n); }
void __aeabi_memset(void* d, size_t n, int c) { memset(d, c, n); }
void __aeabi_memset4(void* d, size_t n, int c) { memset(d, c, n); }
void __aeabi_memset8(void* d, size_t n, int c) { memset(d, c, n); }
void __aeabi_memclr(void* d, size_t n) { memset(d, 0, n); }
void __aeabi_memclr4(void* d, size_t n) { memset(d, 0, n); }
void __aeabi_memclr8(void* d, size_t n) { memset(d, 0, n); }
#endif

uint64_t div10_u64(uint64_t u, uint32_t* r) {
  uint64_t q = (u >> 1) + (u >> 2);
  q += q >> 4;
  q += q >> 8;
  q += q >> 16;
  q += q >> 32;
  q >>= 3;
  uint64_t rem = u - q * 10;
  while (rem > 9) { q++; rem -= 10; }
  *r = (uint32_t)rem;
  return q;
}

void ob_s(struct ob* o, const char* s) {
  while (*s && o->p < o->e) *o->p++ = *s++;
}

void ob_d(struct ob* o, int64_t v) {
  char b[21];
  int n = 0;
  uint64_t u = v < 0 ? (uint64_t)(-v) : (uint64_t)v;
  do { uint32_t r; u = div10_u64(u, &r); b[n++] = (char)('0' + r); } while (u);
  if (v < 0 && o->p < o->e) *o->p++ = '-';
  while (n && o->p < o->e) *o->p++ = b[--n];
}

void ob_x(struct ob* o, uint32_t v) {
  for (int i = 28; i >= 0 && o->p < o->e; i -= 4)
    *o->p++ = "0123456789abcdef"[(v >> i) & 15];
}

void ob_kv(struct ob* o, const char* k, int64_t v) {
  ob_s(o, k);
  ob_s(o, " ");
  ob_d(o, v);
  ob_s(o, "\n");
}

const char* parse_int(const char* s, const char* e, int32_t* v) {
  int neg = 0;
  int32_t x = 0;
  while (s < e && *s == ' ') s++;
  if (s < e && (*s == '-' || *s == '+')) neg = *s++ == '-';
  if (s >= e || *s < '0' || *s > '9') return 0;
  while (s < e && *s >= '0' && *s <= '9') {
    if (x > 100000000) return 0;
    x = x * 10 + (*s++ - '0');
  }
  *v = neg ? -x : x;
  return s;
}
