// SPDX-License-Identifier: MIT-0
#include "div.h"

/* No / or % in this file: they would call back into it. */

uint32_t div_u32(uint32_t n, uint32_t d, uint32_t* rem) {
  uint32_t q = 0;
  if (d == 0 || n < d) { *rem = n; return 0; }
  int s = __builtin_clz(d) - __builtin_clz(n);
  d <<= s;
  for (; s >= 0; s--) {
    q <<= 1;
    if (n >= d) { n -= d; q |= 1; }
    d >>= 1;
  }
  *rem = n;
  return q;
}

int32_t div_s32(int32_t n, int32_t d, int32_t* rem) {
  uint32_t r;
  uint32_t un = n < 0 ? 0u - (uint32_t)n : (uint32_t)n;
  uint32_t ud = d < 0 ? 0u - (uint32_t)d : (uint32_t)d;
  uint32_t q = div_u32(un, ud, &r);
  *rem = (int32_t)(n < 0 ? 0u - r : r);
  return (int32_t)((n < 0) != (d < 0) ? 0u - q : q);
}

uint64_t div_u64(uint64_t n, uint64_t d, uint64_t* rem) {
  if (!(n >> 32) && !(d >> 32)) {
    uint32_t r;
    uint32_t q = div_u32((uint32_t)n, (uint32_t)d, &r);
    *rem = r;
    return q;
  }
  uint64_t q = 0;
  if (d == 0 || n < d) { *rem = n; return 0; }
  int s = __builtin_clzll(d) - __builtin_clzll(n);
  d <<= s;
  for (; s >= 0; s--) {
    q <<= 1;
    if (n >= d) { n -= d; q |= 1; }
    d >>= 1;
  }
  *rem = n;
  return q;
}

int64_t div_s64(int64_t n, int64_t d, int64_t* rem) {
  uint64_t r;
  uint64_t un = n < 0 ? 0ull - (uint64_t)n : (uint64_t)n;
  uint64_t ud = d < 0 ? 0ull - (uint64_t)d : (uint64_t)d;
  uint64_t q = div_u64(un, ud, &r);
  *rem = (int64_t)(n < 0 ? 0ull - r : r);
  return (int64_t)((n < 0) != (d < 0) ? 0ull - q : q);
}
