// SPDX-License-Identifier: MIT-0
// Calibration experiments, compiled in with -DCFG_EXPERIMENT: what moves the
// fixed offsets (a CPTS restart, a new link), and whether the start of a
// transmission can be predicted from the one before it.
#pragma once
#include <stdint.h>

/* Once a second. Returns 1 if it restarted the CPTS or the link. */
int exp_second(uint32_t up_s, int locked);
/* A frame the switch discards, sent only to learn when a transmission starts. */
int exp_build_primer(uint8_t* out, const uint8_t mac[6], const uint8_t ip[4]);
void exp_pair(int32_t first_ns, int32_t second_ns);
int exp_events_text(char* buf, int max); /* "n up_s kind sync_n": 1 CPTS restart, 2 link restart */
int exp_pairs_text(char* buf, int max);  /* "n first_ns second_ns" */
