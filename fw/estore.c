// SPDX-License-Identifier: MIT-0
#include "estore.h"
#include "i2c.h"
#include "lib.h"
#include "tblpack.h"
#include "tcxo.h"

#define DEV0 0x50
#define PAGE 16
#define BLOCK_PAGES 15 /* pages of a block in use: all but its first */
#define SLOT_BLOCKS 4
#define CHUNKS (TP_SLOT_BYTES / PAGE)
#define NACK_MAX 400 /* tries while the chip is busy writing a page: 5 ms */
#define STUCK_S 10
_Static_assert(CHUNKS == SLOT_BLOCKS * BLOCK_PAGES && PAGE <= I2C_MAX, "a copy is whole pages of four blocks");

enum { S_OFF, S_HDR, S_BODY, S_IDLE, S_PROG, S_VERIFY };
static struct store_stats st;
static uint8_t img[TP_SLOT_BYTES], back[PAGE], hdr[2][PAGE];
static uint8_t state, slot, want, flying, order[2], tries;
static int chunk, chunks, nacks;
static uint32_t age_s, saved_n, busy_s;

const struct store_stats* store_get_stats(void) { return &st; }

void store_init(void) {
  memset(&st, 0, sizeof st);
  want = flying = 0;
  age_s = saved_n = busy_s = 0;
  slot = 0;
  chunk = 0;
  nacks = 0;
  state = S_HDR;
  st.busy = 1;
}

void store_request(void) { want = 1; }

static int start(int wr, int s, int c, uint8_t* p) {
  uint8_t dev = (uint8_t)(DEV0 + s * SLOT_BLOCKS + c / BLOCK_PAGES);
  uint8_t word = (uint8_t)(PAGE + (c % BLOCK_PAGES) * PAGE);
  return wr ? i2c_write(dev, word, p, PAGE) : i2c_read(dev, word, p, PAGE);
}

static void idle(void) {
  state = S_IDLE;
  st.busy = 0;
  age_s = 0;
}

/* Read the next candidate copy, newest first, or give up on a saved table. */
static void next_copy(void) {
  while (tries < 2) {
    int s = order[tries++];
    uint32_t seq;
    int len;
    if (!tp_header(hdr[s], &seq, &len)) continue;
    slot = (uint8_t)s;
    memcpy(img, hdr[s], PAGE);
    chunks = (len + PAGE - 1) / PAGE;
    st.bytes = (uint32_t)len;
    st.seq = seq;
    chunk = 1;
    state = S_BODY;
    return;
  }
  st.seq = 0;
  st.bytes = 0;
  idle();
}

static void headers_read(void) {
  uint32_t q[2] = {0, 0};
  int len, ok0 = tp_header(hdr[0], &q[0], &len), ok1 = tp_header(hdr[1], &q[1], &len);
  int newest = ok0 && ok1 ? (int32_t)(q[1] - q[0]) > 0 : ok1;
  order[0] = (uint8_t)newest;
  order[1] = (uint8_t)!newest;
  tries = 0;
  st.ready = 1;
  next_copy();
}

static void save_done(int ok) {
  if (ok) {
    st.seq++;
    st.saves++;
    saved_n = tcxo_get_table()->global_n;
  } else {
    st.errors++;
    slot = !slot; /* the good copy is still the other one */
  }
  idle();
}

static void failed(void) {
  if (state == S_HDR) { /* no EEPROM */
    state = S_OFF;
    st.busy = 0;
  } else if (state == S_BODY) {
    st.errors++;
    next_copy();
  } else {
    save_done(0);
  }
}

static void done(void) {
  switch (state) {
    case S_HDR:
      if (++chunk == 2) headers_read();
      break;
    case S_BODY:
      memcpy(img + chunk * PAGE, back, PAGE);
      if (++chunk < chunks) break;
      if (tp_unpack(img, chunks * PAGE, tcxo_get_table())) { st.errors++; next_copy(); break; }
      tcxo_table_loaded();
      st.loaded = 1;
      saved_n = tcxo_get_table()->global_n;
      idle();
      break;
    case S_PROG:
      /* the header goes last: without it the copy is void */
      if (chunk-- == 0) { chunk = 0; state = S_VERIFY; }
      break;
    default: /* S_VERIFY */
      if (memcmp(back, img + chunk * PAGE, PAGE)) { save_done(0); break; }
      if (++chunk == chunks) save_done(1);
      break;
  }
}

void store_step(void) {
  if (state == S_OFF || state == S_IDLE) return;
  if (!flying) {
    if (i2c_busy()) return;
    int r = state == S_HDR    ? start(0, chunk, 0, hdr[chunk])
            : state == S_PROG ? start(1, slot, chunk, img + chunk * PAGE)
                              : start(0, slot, chunk, back);
    flying = r == 0;
    return;
  }
  int r = i2c_poll();
  if (!r) return;
  flying = 0;
  if (r > 0) { nacks = 0; done(); return; }
  /* no answer while the chip writes a page, which a reset may have cut into */
  if (r == -I2C_E_NACK && ++nacks < NACK_MAX) return;
  nacks = 0;
  failed();
}

void store_second(void) {
  if (state == S_OFF) return;
  if (state != S_IDLE) {
    if (++busy_s > STUCK_S && !flying) { busy_s = 0; failed(); }
    return;
  }
  busy_s = 0;
  age_s++;
  uint32_t fresh = tcxo_get_table()->global_n - saved_n;
  if ((want && fresh) || (age_s >= STORE_PERIOD_S && fresh >= STORE_MIN_NEW)) {
    /* the older copy is the one given up; with none loaded, either */
    slot = st.seq || st.loaded ? !slot : 0;
    int len = tp_pack(tcxo_get_table(), st.seq + 1, img);
    chunks = (len + PAGE - 1) / PAGE;
    st.bytes = (uint32_t)len;
    chunk = chunks - 1;
    state = S_PROG;
    st.busy = 1;
  }
  want = 0;
}
