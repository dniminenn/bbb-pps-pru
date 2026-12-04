// SPDX-License-Identifier: MIT-0
#include "prusim.h"
#include <stdio.h>
#include <string.h>

#define DRAM_SIZE 0x2000u
#define CFG_BASE 0x26000u
#define ECAP_BASE 0x30000u

static const uint8_t fstart[8] = {0, 1, 2, 3, 0, 1, 2, 0};
static const uint8_t flen[8] = {1, 1, 1, 1, 2, 2, 2, 4};

static int fail(struct sim* s, const char* what, uint32_t op) {
  fprintf(stderr, "sim: %s at pc %u (0x%08x)\n", what, s->pc, op);
  s->error = 1;
  return -1;
}

void sim_init(struct sim* s, const uint32_t* text, uint32_t words, uint8_t* dram) {
  memset(s, 0, sizeof *s);
  s->text = text;
  s->words = words;
  s->dram = dram;
  s->ecctl2 = 6; /* reset value */
  s->syscfg = 0x1A;
}

uint32_t sim_reg(const struct sim* s, int n) {
  uint32_t v;
  memcpy(&v, s->r + 4 * n, 4);
  return v;
}

static uint32_t rd_field(struct sim* s, int reg, int f) {
  if (reg == 31) {
    uint32_t v = s->h.pin16(s, s->cyc) ? 1u << 16 : 0;
    return f == 7 ? v : (v >> (8 * fstart[f])) & (flen[f] == 1 ? 0xFFu : 0xFFFFu);
  }
  uint32_t v = 0;
  for (int i = 0; i < flen[f]; i++) v |= (uint32_t)s->r[4 * reg + fstart[f] + i] << (8 * i);
  return v;
}

static void wr_field(struct sim* s, int reg, int f, uint32_t v) {
  for (int i = 0; i < flen[f]; i++) s->r[4 * reg + fstart[f] + i] = (uint8_t)(v >> (8 * i));
}

void sim_pps(struct sim* s, uint64_t at) {
  if (s->cap_n < (int)(sizeof s->cap_at / sizeof s->cap_at[0])) s->cap_at[s->cap_n++] = at;
}

static void ecap_update(struct sim* s, uint64_t t) {
  while (s->cap_i < s->cap_n && s->cap_at[s->cap_i] <= t) {
    s->cap1 = sim_tsctr(s, s->cap_at[s->cap_i]);
    s->ecflg |= 1u << 1;
    s->cap_i++;
  }
}

/* byte-wise access to the local data space; 0 or -1 */
static int local_rw(struct sim* s, int write, uint32_t a, uint8_t* buf, uint32_t n, uint64_t t) {
  if (a + n <= DRAM_SIZE) {
    if (write) memcpy(s->dram + a, buf, n);
    else memcpy(buf, s->dram + a, n);
    return 0;
  }
  if (a == CFG_BASE + 4 && n == 4) {
    if (write) memcpy(&s->syscfg, buf, 4);
    else memcpy(buf, &s->syscfg, 4);
    return 0;
  }
  if (a >= ECAP_BASE && a + n <= ECAP_BASE + 0x60) {
    uint32_t off = a - ECAP_BASE;
    ecap_update(s, t);
    if (!write) {
      uint8_t img[0x60] = {0};
      uint32_t ts = sim_tsctr(s, t);
      memcpy(img + 0x00, &ts, 4);
      memcpy(img + 0x08, &s->cap1, 4);
      memcpy(img + 0x28, &s->ecctl1, 2);
      memcpy(img + 0x2A, &s->ecctl2, 2);
      memcpy(img + 0x2E, &s->ecflg, 2);
      memcpy(buf, img + off, n);
      return 0;
    }
    uint16_t v;
    if (n != 2) return -1;
    memcpy(&v, buf, 2);
    if (off == 0x28) s->ecctl1 = v;
    else if (off == 0x2A) s->ecctl2 = v;
    else if (off == 0x30) s->ecflg &= (uint16_t)~v;
    else return -1; /* TSCTR and the rest are never written */
    return 0;
  }
  return -1;
}

static int mem(struct sim* s, uint32_t op, int load, int cbase) {
  int rd = op & 31, boff = (op >> 5) & 3;
  int base = (op >> 8) & 31;
  uint32_t utmp = ((op >> 25) & 7) << 4 | ((op >> 13) & 7) << 1 | ((op >> 7) & 1);
  if (utmp >= 124) return fail(s, "register burst count", op);
  uint32_t n = utmp + 1;
  uint32_t off = (op & (1u << 24)) ? (op >> 16) & 0xFF : rd_field(s, (op >> 16) & 31, (op >> 21) & 7);
  uint32_t a;
  if (cbase) {
    if (base == 3) a = ECAP_BASE;
    else if (base == 4) a = CFG_BASE;
    else return fail(s, "constant table entry", op);
  } else {
    a = rd_field(s, base, 7);
  }
  a += off;
  uint32_t ro = 4 * rd + boff;
  if (ro + n > 124) return fail(s, "register range", op);
  int kind = a >= 0x80000 ? SIM_OCP : a < DRAM_SIZE ? SIM_DRAM : a >= ECAP_BASE ? SIM_ECAP : SIM_CFG;
  uint32_t pre = 0, post = 1;
  s->h.cost(s, kind, !load, a, &pre, &post);
  if (pre + post < 1) post = 1;
  uint64_t t = s->cyc + pre;
  s->last_issue = s->cyc;
  if (kind == SIM_OCP) {
    if (n != 4) return fail(s, "OCP burst", op);
    uint32_t v;
    if (load) {
      v = s->h.ocp_read(s, a);
      memcpy(s->r + ro, &v, 4);
    } else {
      memcpy(&v, s->r + ro, 4);
      s->h.ocp_write(s, a, v, s->cyc, s->cyc + pre + post);
    }
  } else if (local_rw(s, !load, a, s->r + ro, n, t)) {
    return fail(s, "local address", op);
  }
  s->cyc += pre + post;
  s->pc++;
  return 0;
}

int sim_step(struct sim* s) {
  if (s->halted || s->error) return -1;
  if (s->pc >= s->words) return fail(s, "pc outside the program", 0);
  uint32_t op = s->text[s->pc];
  uint32_t top4 = op >> 28;

  if ((op >> 29) == 0) { /* arithmetic and logic */
    int alu = (op >> 25) & 15;
    uint32_t a = rd_field(s, (op >> 8) & 31, (op >> 13) & 7);
    uint32_t b = (op & (1u << 24)) ? (op >> 16) & 0xFF : rd_field(s, (op >> 16) & 31, (op >> 21) & 7);
    uint32_t v;
    switch (alu) {
      case 0: v = a + b; break;
      case 2: v = a - b; break;
      case 4: v = a << (b & 31); break;
      case 5: v = a >> (b & 31); break;
      case 8: v = a & b; break;
      case 9: v = a | b; break;
      case 10: v = a ^ b; break;
      case 14: v = a & ~(1u << (b & 31)); break;
      case 15: v = a | (1u << (b & 31)); break;
      default: return fail(s, "ALU op not modelled", op);
    }
    if ((op & 31) == 31 || (op & 31) == 30) return fail(s, "write to r30/r31", op);
    wr_field(s, op & 31, (op >> 5) & 7, v);
    s->pc++;
    s->cyc++;
    return 0;
  }
  if ((op >> 24) == 0x24) { /* LDI */
    if ((op & 31) >= 30) return fail(s, "write to r30/r31", op);
    wr_field(s, op & 31, (op >> 5) & 7, (op >> 8) & 0xFFFF);
    s->pc++;
    s->cyc++;
    return 0;
  }
  if ((op >> 25) == 0x11 || (op >> 25) == 0x10) { /* JAL, JMP */
    uint32_t to = (op & (1u << 24)) ? (op >> 8) & 0xFFFF : rd_field(s, (op >> 16) & 31, (op >> 21) & 7);
    if ((op >> 25) == 0x11) wr_field(s, op & 31, (op >> 5) & 7, s->pc + 1);
    s->pc = to;
    s->cyc++;
    return 0;
  }
  if ((op >> 25) == 0x15) {
    s->halted = 1;
    return -1;
  }
  uint32_t top5 = op >> 27;
  if ((top5 >= 0x09 && top5 <= 0x0F) || top5 == 0x19 || top5 == 0x1A) { /* quick branches */
    int32_t off = (int32_t)(((op >> 25) & 3) << 8 | (op & 0xFF));
    if (off & 0x200) off -= 0x400;
    uint32_t r = rd_field(s, (op >> 8) & 31, (op >> 13) & 7);
    uint32_t o = (op & (1u << 24)) ? (op >> 16) & 0xFF : rd_field(s, (op >> 16) & 31, (op >> 21) & 7);
    int take;
    switch (top5) {
      case 0x0C: take = o > r; break;
      case 0x09: take = o < r; break;
      case 0x0A: take = o == r; break;
      case 0x0E: take = o >= r; break;
      case 0x0B: take = o <= r; break;
      case 0x0D: take = o != r; break;
      case 0x0F: take = 1; break;
      case 0x1A: take = (r >> (o & 31)) & 1; break;
      default: take = !((r >> (o & 31)) & 1); break;
    }
    s->pc = take ? (uint32_t)((int32_t)s->pc + off) : s->pc + 1;
    s->cyc++;
    return 0;
  }
  if (top4 == 0xF) return mem(s, op, 1, 0);
  if (top4 == 0xE) return mem(s, op, 0, 0);
  if (top4 == 0x9) return mem(s, op, 1, 1);
  if (top4 == 0x8) return mem(s, op, 0, 1);
  return fail(s, "instruction not modelled", op);
}
