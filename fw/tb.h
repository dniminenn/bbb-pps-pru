// SPDX-License-Identifier: MIT-0
// The time base: GPS sentences label the pulses PRU0 captures, clock.c fits
// them, and any eCAP or CPTS count can then be read as NTP time.
#pragma once
#include <stdint.h>

void tb_init(void);
/* Every pass of the main loop: bytes from the receiver. */
void tb_poll(void);
/* A pulse was captured at eCAP count `cap`. in_step: it directly follows the
 * previous one seen, so the last sentence names the second before it. */
void tb_pps(uint32_t cap, int in_step);
/* Once a second, network or not: the clock, the holdover oscillator, the RTC. */
void tb_second(void);
/* The time may be served: disciplined by GPS, or holding over within limits. */
int tb_locked(void);
int tb_holdover(void);
int64_t tb_disp_ns(void); /* how wrong the served time may be */
int64_t tb_grow_ns(void); /* the part of that which holdover added */
/* Test: act as if no pulse arrives for this many seconds. */
void tb_ignore_pps(uint32_t s);
int tb_hold_text(char* buf, int max);
/* NTP time of eCAP count t plus extra_q16 ticks (Q16). 0 when not locked. */
#define NS_Q16 13107 /* ticks per nanosecond, Q16: a tick is 5 ns */
int tb_ntp_tsctr(uint32_t t, int32_t extra_q16, uint32_t* sec, uint32_t* frac);
/* NTP time of a CPTS count from now or the last two seconds, moved by
 * shift_ns. 0 when not locked or the counters are not yet related. */
int tb_ntp_cpts(uint32_t c, int32_t shift_ns, uint32_t* sec, uint32_t* frac);
int tb_text(char* buf, int max);
