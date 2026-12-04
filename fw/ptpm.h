// SPDX-License-Identifier: MIT-0
// Just enough IEEE 1588 over UDP/IPv4 to measure this clock against a
// grandmaster: read Sync, Follow_Up and Delay_Resp, send Delay_Req. Pure.
#pragma once
#include <stdint.h>

enum { PTP_SYNC = 0, PTP_DELAY_REQ = 1, PTP_FOLLOW_UP = 8, PTP_DELAY_RESP = 9 };
#include "ptp.h" /* port numbers */

struct ptp_msg {
  uint8_t type, two_step;
  uint16_t seq;
  uint8_t src[10]; /* sourcePortIdentity */
  uint8_t req[10]; /* Delay_Resp: requestingPortIdentity */
  uint32_t sec, ns; /* the message's timestamp, seconds modulo 2^32 */
  int32_t corr_ns;  /* correctionField, whole nanoseconds */
};

/* A PTPv2 message of `domain` in an untagged IPv4 UDP frame, whatever its
 * destination. 1 when it is one of the four types above. */
int ptp_parse(const uint8_t* f, int len, int domain, struct ptp_msg* m);
/* clockIdentity from the MAC (EUI-64), port 1 */
void ptp_port_id(uint8_t id[10], const uint8_t mac[6]);
/* A Delay_Req to the PTP group. Returns the frame length; checksum is set. */
int ptp_build_delay_req(uint8_t* out, const uint8_t mac[6], const uint8_t ip[4],
                        int domain, uint16_t seq);
