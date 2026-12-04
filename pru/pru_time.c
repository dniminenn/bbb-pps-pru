// SPDX-License-Identifier: MIT-0
#include "pru_time.h"

#define KF_MAX_W 65536u      /* ticks: a bracket wider than 328 us is not a measurement */
#define KF_MAX_DEV 1048576   /* ns from the first sample: a mispaired event */

int32_t pru_fdiv5(int32_t x, uint32_t* rem) {
  /* u = x + 2^31 >= 0; u / 5 exactly by the reciprocal; 2^31 = 5 * 429496729 + 3 */
  uint32_t u = (uint32_t)x + 0x80000000u;
  uint32_t q = (uint32_t)(((uint64_t)u * 0xCCCCCCCDu) >> 34);
  int32_t r = (int32_t)(u - q * 5u) - 3;
  int32_t qq = (int32_t)(q - 429496729u);
  if (r < 0) {
    r += 5;
    qq -= 1;
  }
  *rem = (uint32_t)r;
  return qq;
}

uint32_t pru_cpts_to_tsctr(uint32_t c, uint32_t k, uint32_t t_ref, uint32_t* rem_ns) {
  int32_t d = (int32_t)(4u * c - k - 5u * t_ref);
  return t_ref + (uint32_t)pru_fdiv5(d, rem_ns);
}

uint32_t pru_tsctr_to_cpts(uint32_t t, uint32_t t_ns, uint32_t k, uint32_t c_ref, uint32_t* rem_ns) {
  int32_t d = (int32_t)(5u * t + t_ns + k - 4u * c_ref);
  *rem_ns = (uint32_t)d & 3u;
  return c_ref + (uint32_t)(d >> 2); /* arithmetic shift: floor */
}

void pru_kfilt_reset(struct pru_kfilt* f) {
  f->n = 0;
  f->rejected = 0;
}

int pru_kfilt_add(struct pru_kfilt* f, uint32_t c, uint32_t t1, uint32_t t3) {
  uint32_t a = 4u * c - 5u * t1;
  uint32_t w = t3 - t1;
  if (f->n == PRU_KF_MAX) return -1;
  if (w > KF_MAX_W) {
    f->rejected++;
    return -1;
  }
  if (f->n == 0) f->a0 = a;
  int32_t da = (int32_t)(a - f->a0);
  if (da > KF_MAX_DEV || da < -KF_MAX_DEV) {
    f->rejected++;
    return -1;
  }
  f->d2[f->n] = 2 * da - 5 * (int32_t)w; /* centre: t1 + w/2 ticks = 5*t1 + 2.5*w ns */
  f->w[f->n] = w;
  f->n++;
  return 0;
}

static uint32_t udiv32(uint32_t num, uint32_t den) {
  uint32_t q = 0, r = 0;
  for (int i = 31; i >= 0; i--) {
    r = r << 1 | ((num >> i) & 1u);
    if (r >= den) {
      r -= den;
      q |= 1u << i;
    }
  }
  return q;
}

int pru_kfilt_get(const struct pru_kfilt* f, uint32_t slack, uint32_t* k, uint32_t* wmin,
                  uint32_t* used) {
  if (!f->n) return 0;
  uint32_t m = f->w[0];
  for (uint32_t i = 1; i < f->n; i++)
    if (f->w[i] < m) m = f->w[i];
  int32_t sum = 0;
  uint32_t u = 0;
  for (uint32_t i = 0; i < f->n; i++)
    if (f->w[i] <= m + slack) {
      sum += f->d2[i];
      u++;
    }
  /* sum / (2u), rounded half away from zero; |sum| < 2^28 */
  uint32_t den = 2u * u;
  uint32_t mag = udiv32((uint32_t)(sum < 0 ? -sum : sum) + u, den);
  *k = f->a0 + (sum < 0 ? 0u - mag : mag);
  *wmin = m;
  *used = u;
  return 1;
}

uint64_t pru_extend(uint64_t prev, uint32_t raw) {
  return prev + (uint64_t)(int64_t)(int32_t)(raw - (uint32_t)prev);
}
