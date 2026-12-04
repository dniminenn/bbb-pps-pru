// SPDX-License-Identifier: MIT-0
#include "ntp.h"
#include "lib.h"
#include "proto.h"

static struct ntp_peer peers[NTP_PEERS];

struct ntp_peer* ntp_peer_for(const uint8_t ip[4]) {
  uint32_t a = ((uint32_t)ip[0] << 24) | ((uint32_t)ip[1] << 16) |
               ((uint32_t)ip[2] << 8) | ip[3];
  return &peers[(a * 2654435761u) >> 26];
}

int ntp_request_ok(const uint8_t* req, int len) {
  if (len < 48) return 0;
  int mode = req[0] & 7;
  return mode == 3 || mode == 0;
}

int ntp_reply(uint8_t rsp[48], const uint8_t* req, const struct ntp_peer* p,
              int locked, uint32_t t2s, uint32_t t2f, uint32_t ref_sec,
              uint32_t root_disp) {
  memset(rsp, 0, 48);
  int vn = (req[0] >> 3) & 7;
  if (vn < 3) vn = 3;
  if (vn > 4) vn = 4;
  rsp[0] = (uint8_t)(((locked ? 0 : 3) << 6) | (vn << 3) | 4);
  rsp[1] = locked ? 1 : 16;
  rsp[2] = req[2];
  rsp[3] = 0xE4; /* 2^-28 s: the time stamps resolve 4 ns */
  put32(rsp + 8, root_disp); /* units of 2^-16 s */
  if (locked) {
    rsp[12] = 'G'; rsp[13] = 'P'; rsp[14] = 'S';
    put32(rsp + 16, ref_sec);
  }
  put32(rsp + 32, t2s);
  put32(rsp + 36, t2f);
  /* RFC 9769: interleaved when the origin echoes our last receive stamp and
   * the request's receive and transmit fields differ. */
  int il = locked && p->valid && memcmp(req + 32, req + 40, 8) != 0 &&
           memcmp(req + 24, p->rx, 8) == 0;
  if (il) {
    memcpy(rsp + 24, req + 32, 8);
    memcpy(rsp + 40, p->tx, 8);
  } else {
    memcpy(rsp + 24, req + 40, 8);
  }
  return il;
}

void ntp_sent(struct ntp_peer* p, const uint8_t rsp[48], uint32_t t3s,
              uint32_t t3f) {
  put32(p->tx, t3s);
  put32(p->tx + 4, t3f);
  memcpy(p->rx, rsp + 32, 8);
  /* the two must differ or the client cannot tell the modes apart */
  if (memcmp(p->tx, p->rx, 8) == 0) p->tx[7] ^= 1;
  p->valid = 1;
}

int32_t ntp_frame_ns(int plen, int tagged, uint32_t speed_mbps) {
  /* Ethernet, IPv4 and UDP headers, and the frame check sequence */
  int bytes = 14 + (tagged ? 4 : 0) + 20 + 8 + plen + 4;
  return bytes * (speed_mbps == 10 ? 800 : 80);
}
