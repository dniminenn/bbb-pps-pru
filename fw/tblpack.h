// SPDX-License-Identifier: MIT-0
// The learned TCXO table as one copy in the EEPROM: a header, the values that
// are not per temperature, then both edges of every quarter degree in one
// run of quarter degrees. Pure.
#pragma once
#include "tcxo.h"
#include <stdint.h>

#define TP_SLOT_BYTES 960 /* one copy at most */
#define TP_HDR 16
#define TP_FIXED 24
#define TP_BIN 6
#define TP_MAX_BINS ((TP_SLOT_BYTES - TP_HDR - TP_FIXED) / TP_BIN)

/* Fills img (TP_SLOT_BYTES) and returns the bytes used. When more quarter
 * degrees are learned than fit, the run holding the most learning is kept. */
int tp_pack(const struct tcxo_table* t, uint32_t seq, uint8_t* img);
/* A header (TP_HDR bytes): 1 with its sequence number and the copy's length. */
int tp_header(const uint8_t* hdr, uint32_t* seq, int* len);
/* A whole copy into *t, the quarter degrees it does not hold cleared.
 * 0, or -1 with *t untouched when the copy is damaged. */
int tp_unpack(const uint8_t* img, int len, struct tcxo_table* t);
