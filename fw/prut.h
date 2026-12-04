// SPDX-License-Identifier: MIT-0
// PRU bring-up and measurements: PPS captures, the 32 kHz snapshots, the
// constant between the two counters, and how late a timed write lands.
#pragma once
#include <stdint.h>

/* Once, after hw_init(). */
void prut_init(void);
/* Every pass of the main loop. */
void prut_poll(void);
/* Once a second, with Ethernet up: bridge samples and timed-write trials. */
void prut_second(void);
/* 1 once the constant K (ns, mod 2^32) between the counters is known. */
int prut_k(uint32_t* k);
/* The CPTS counter was restarted: K must be measured again. */
void prut_k_reset(void);
/* ns from the timed start to the transmit stamp of the last prut_send(), or
 * INT32_MIN when it was not timed or not stamped. */
extern int32_t prut_last_txstart;
/* An eCAP count lead_us from now, to hand to prut_send(). */
uint32_t prut_target(uint32_t lead_us);
/* Sends a frame so that PRU1 starts it at eCAP count `target`. 0: not sent.
 * 2: started on time. 1: started late, by this core. *stamped and *tx_cpts:
 * its transmit stamp. */
int prut_send(const uint8_t* frame, int len, uint32_t target, uint32_t* tx_cpts, int* stamped);
/* The same for a frame that does not say when it leaves: the time is chosen
 * once the frame is ready, and returned in *target. */
int prut_send_soon(const uint8_t* frame, int len, uint32_t* target, uint32_t* tx_cpts, int* stamped);
int prut_latch_text(char* buf, int max);   /* "n ns": timed push to CPTS latch */
int prut_txstart_text(char* buf, int max); /* "n ns": timed start to transmit stamp */
int prut_text(char* buf, int max);     /* counters */
int prut_pps_text(char* buf, int max); /* "n count cap det k cpts rem sync_n" lines */
