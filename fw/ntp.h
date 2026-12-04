// SPDX-License-Identifier: MIT-0
// NTP server packets, basic and interleaved (RFC 9769). Pure.
#pragma once
#include <stdint.h>

struct ntp_peer {
  uint8_t rx[8]; /* receive stamp we put in this peer's last response */
  uint8_t tx[8]; /* measured transmit time of that response */
  uint8_t valid;
};

#define NTP_PEERS 64
struct ntp_peer* ntp_peer_for(const uint8_t ip[4]);
int ntp_request_ok(const uint8_t* req, int len);
/* From a request's first bit on the wire to its last, ns: NTP receive times are
 * taken at the end of the frame, as chrony does. plen: the UDP payload. */
int32_t ntp_frame_ns(int plen, int tagged, uint32_t speed_mbps);
/* Fill a 48-byte response. Returns 1 when it is interleaved (RFC 9769), in
 * which case the transmit field already holds the previous measured stamp;
 * returns 0 for basic mode, where the caller writes the transmit field. */
int ntp_reply(uint8_t rsp[48], const uint8_t* req, const struct ntp_peer* p,
              int locked, uint32_t t2s, uint32_t t2f, uint32_t ref_sec,
              uint32_t root_disp);
/* The response left at t3: advance the peer's interleaved chain. */
void ntp_sent(struct ntp_peer* p, const uint8_t rsp[48], uint32_t t3s,
              uint32_t t3f);
