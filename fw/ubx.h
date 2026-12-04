// SPDX-License-Identifier: MIT-0
// u-blox binary protocol: the time of each navigation solution. Pure.
#pragma once
#include <stdint.h>

/* Feed one received byte. Returns 1 when a UBX-NAV-PVT with a good checksum,
 * a fix and a fully resolved UTC date and time has just ended; *ntp_sec is the
 * second it names (NTP era seconds). */
int ubx_feed(uint8_t c, uint32_t* ntp_sec);
/* From the last UBX-NAV-PVT with a good checksum: fix type (3: 3D) and
 * satellites used. */
extern uint8_t ubx_fix, ubx_sats;
/* Sent to the receiver, asks for UBX-NAV-PVT. */
#define UBX_WANT_PVT_LEN 11
extern const uint8_t ubx_want_pvt[UBX_WANT_PVT_LEN];
