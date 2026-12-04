// SPDX-License-Identifier: MIT-0
// Keeps the learned TCXO table across restarts in the 2 KB EEPROM beside the
// DS3231 (eight 256-byte blocks at 0x50..0x57, 16-byte pages): two copies
// written in turn, so that a write cut short leaves the previous one intact.
// The first page of every block is left alone: something outside this
// firmware has written there.
#pragma once
#include <stdint.h>

#define STORE_PERIOD_S 3600
#define STORE_MIN_NEW 300 /* learning samples since the last save */

struct store_stats {
  uint8_t ready;  /* the EEPROM answers */
  uint8_t loaded; /* a saved table was restored at start */
  uint8_t busy;
  uint32_t seq, saves, errors;
  uint32_t bytes; /* length of the last copy read or written */
};

/* After i2c_init() succeeded. The saved table is read over the next passes. */
void store_init(void);
/* Every pass of the main loop: at most one bus transfer under way. */
void store_step(void);
/* Once a second. */
void store_second(void);
/* Save now if anything was learned since the last save. */
void store_request(void);
const struct store_stats* store_get_stats(void);
