// SPDX-License-Identifier: MIT-0
// u-blox binary protocol: the time of each navigation solution and how far
// off the edge of the next pulse will be. Pure.
#pragma once
#include <stdint.h>

/* Feed one received byte. Returns 1 when a UBX-NAV-PVT with a good checksum,
 * a fix and a fully resolved UTC date and time has just ended; *ntp_sec is the
 * second it names (NTP era seconds). */
int ubx_feed(uint8_t c, uint32_t* ntp_sec);
/* From the last UBX-NAV-PVT with a good checksum: fix type (3: 3D) and
 * satellites used. */
extern uint8_t ubx_fix, ubx_sats;
/* and the GPS time of week of that solution, ms */
extern uint32_t ubx_itow_ms;
/* From UBX-TIM-TP, counted in ubx_tp_n: the time of week of the pulse to come,
 * ms, and how long after its edge the second begins, ps. Flags bit 0: the time
 * of week is UTC, not GPS; bit 4: the error is not known. */
extern uint32_t ubx_tp_n, ubx_tp_tow_ms;
extern int32_t ubx_tp_qerr_ps;
extern uint8_t ubx_tp_flags;
/* Sent to the receiver, asks for UBX-NAV-PVT. */
#define UBX_WANT_PVT_LEN 11
extern const uint8_t ubx_want_pvt[UBX_WANT_PVT_LEN];
/* and for UBX-TIM-TP */
#define UBX_WANT_TP_LEN 11
extern const uint8_t ubx_want_tp[UBX_WANT_TP_LEN];
