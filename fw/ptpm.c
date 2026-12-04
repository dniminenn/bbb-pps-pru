// SPDX-License-Identifier: MIT-0
#include "ptpm.h"
#include "lib.h"
#include "proto.h"

static uint16_t get16(const uint8_t* p) { return (uint16_t)((p[0] << 8) | p[1]); }
static uint32_t get32(const uint8_t* p) {
  return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

int ptp_parse(const uint8_t* f, int len, int domain, struct ptp_msg* m) {
  if (len < UDP_PAYLOAD + 44) return 0;
  if (get16(f + 12) != 0x0800) return 0;
  const uint8_t* h = f + ETH_HDR;
  if (h[0] != 0x45 || h[9] != 17 || (get16(h + 6) & 0x3FFF)) return 0;
  const uint8_t* u = h + 20;
  uint16_t dport = get16(u + 2);
  if (dport != PTP_EVENT_PORT && dport != PTP_GENERAL_PORT) return 0;
  int plen = get16(u + 4) - 8;
  if (plen < 44 || plen > len - UDP_PAYLOAD) return 0;
  const uint8_t* p = u + 8;
  if ((p[1] & 0x0F) != 2 || p[4] != (uint8_t)domain) return 0;
  int mlen = get16(p + 2);
  m->type = p[0] & 0x0F;
  int need = m->type == PTP_DELAY_RESP ? 54 : 44;
  if (m->type != PTP_SYNC && m->type != PTP_FOLLOW_UP && m->type != PTP_DELAY_RESP &&
      m->type != PTP_DELAY_REQ)
    return 0;
  if (mlen < need || plen < need) return 0;
  m->two_step = (p[6] & 0x02) != 0;
  m->seq = get16(p + 30);
  memcpy(m->src, p + 20, 10);
  /* correctionField is nanoseconds << 16, 64 bits: keep bits 47:16 */
  m->corr_ns = (int32_t)get32(p + 10);
  m->sec = get32(p + 36);
  m->ns = get32(p + 40);
  if (m->type == PTP_DELAY_RESP) memcpy(m->req, p + 44, 10);
  else memset(m->req, 0, 10);
  return 1;
}

void ptp_port_id(uint8_t id[10], const uint8_t mac[6]) {
  id[0] = mac[0]; id[1] = mac[1]; id[2] = mac[2];
  id[3] = 0xFF; id[4] = 0xFE;
  id[5] = mac[3]; id[6] = mac[4]; id[7] = mac[5];
  id[8] = 0; id[9] = 1;
}

int ptp_build_delay_req(uint8_t* out, const uint8_t mac[6], const uint8_t ip[4],
                        int domain, uint16_t seq) {
  static const uint8_t gmac[6] = {0x01, 0x00, 0x5E, 0x00, 0x01, 0x81};
  static const uint8_t gip[4] = {224, 0, 1, 129};
  uint8_t p[44];
  memset(p, 0, sizeof p);
  p[0] = PTP_DELAY_REQ;
  p[1] = 2;
  p[3] = 44;
  p[4] = (uint8_t)domain;
  ptp_port_id(p + 20, mac);
  p[30] = (uint8_t)(seq >> 8);
  p[31] = (uint8_t)seq;
  p[32] = 1;    /* controlField: Delay_Req */
  p[33] = 0x7F; /* logMessageInterval */
  int len = build_udp(out, mac, ip, gmac, gip, PTP_EVENT_PORT, PTP_EVENT_PORT, p, 44);
  ip_set_ttl(out, 1);
  udp_finish(out);
  return len;
}
