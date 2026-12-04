// SPDX-License-Identifier: MIT-0
// Build-time settings. There is no settings store in this firmware.
#pragma once

/* A board's own address and command token go in config.local.h, which is not tracked. */
#if __has_include("config.local.h")
#include "config.local.h"
#endif
#ifndef CFG_IP
#define CFG_IP {192, 168, 1, 123}
#endif
/* Used only when the control module's MAC ID is unusable (zero or multicast). */
/* A second address on a tagged VLAN, which answers ARP, ping and NTP only.
 * CFG_VLAN is the VLAN number; -1: none. */
#ifndef CFG_VLAN
#define CFG_VLAN (-1)
#define CFG_VLAN_IP {0, 0, 0, 0}
#endif

/* CFG_PROBES: up to four NTP servers to measure against this clock, each an
 * address and whether it is on the VLAN: {{{192, 168, 1, 5}, 0}, {{192, 168, 10, 5}, 1}} */

#ifndef CFG_MAC
#define CFG_MAC {0x02, 0x00, 0x00, 0x00, 0x00, 0x01}
#endif
/* Second word of a state-changing command on the statistics port. */
#ifndef CFG_CMD_TOKEN
#define CFG_CMD_TOKEN "changeme"
#endif

/* PTP domain of the grandmaster the time stamps are measured against (as a
 * silent client: Delay_Req only). */
/* CFG_MEAS_GM, 8 bytes of clockIdentity, pins it; otherwise the first one heard. */
#ifndef CFG_MEAS_DOMAIN
#define CFG_MEAS_DOMAIN 0
#endif

/* The clock: eCAP TSCTR ticks, which wrap every 21.47 s. */
#define TICK_HZ 200000000u
#define FIT_N 32           /* pulses in the clock fit */
#define CLK_MAX_GAP_S 16   /* a longer gap between pulses cannot be counted */
#define CLK_BEND_MIN 16    /* pulses before the fit may bend: fewer and noise bends it */
#define CLK_GATE_FIT 400   /* ticks per second a pulse may be off the fit: 2 us */
#define CLK_GATE_OPEN 40000 /* and before there is a fit: 200 us */

/* Domain to serve PTP in as a grandmaster; -1: do not. */
#ifndef CFG_PTP_DOMAIN
#define CFG_PTP_DOMAIN (-1)
#endif
#define PTP_UTC_OFFSET 37 /* TAI minus UTC, seconds: one more at each leap second */

#define TB_DISP_FLOOR_NS 100 /* error not seen in the fit: the fixed delays' uncertainty */

#ifndef CFG_GPS_BAUD
#define CFG_GPS_BAUD 115200
#endif
#define GPS_BAUD_COLD 9600 /* what the receiver speaks if it lost its settings */
#define GPS_QUIET_S 5
#define GPS_UNLABELLED_S 10
#define GPS_EDGE_ASK_S 60    /* ask again for the pulse edge message this often while it is missing */
#define GPS_EDGE_MAX_PS 30000 /* a larger edge error than a receiver's clock period is not one */
/* Latency between the wire and the time stamps, in nanoseconds: subtracted
 * from receive stamps and added to transmit stamps. */
#ifndef CAL_RX_NS
#define CAL_RX_NS 970
#endif
#ifndef CAL_TX_NS
#define CAL_TX_NS 0
#endif
/* From PRU1's write that starts a reply to its transmit stamp, ns: used for
 * a reply's own transmit field until txg has learned the link's value. */
#ifndef TX_START_NS
#define TX_START_NS 2911
#endif
#define TX_LEAD_US 250 /* a timed send whose content says when it leaves is set this far ahead */
#define TX_SOON_US 40 /* the same once the frame is armed: only PRU1 has to see it */
#define TX_GAP_TICKS 40000 /* from a primer's start to the frame it primes: 200 us */

#define STATS_PORT 9123  /* UDP: statistics and commands */
#define WDT_TIMEOUT_S 16 /* WDT1 period; the loop feeds it every quarter second */
/* Once this address has been spoken to, a warm reset boots this image again. */
/* No frame received for this long, link or not: warm reset. */
#ifndef CFG_RX_IDLE_RESET_S
#define CFG_RX_IDLE_RESET_S 600
#endif
/* No ping or datagram for this address for this long: warm reset. Catches a
 * firmware that receives but cannot be reached. */
#ifndef CFG_PEER_IDLE_RESET_S
#define CFG_PEER_IDLE_RESET_S 3600
#endif
/* Never spoken to for this long: warm reset, to Linux if there was a link. */
#ifndef CFG_UNSERVED_RESET_S
#define CFG_UNSERVED_RESET_S 900
#endif
/* Ethernet bring-up failures in a row before a warm reset. */
#define NET_INIT_TRIES 6
