// SPDX-License-Identifier: MIT-0
#include "proto.h"
#include "lib.h"

static uint16_t get16(const uint8_t* p) { return (uint16_t)((p[0] << 8) | p[1]); }
static void put16(uint8_t* p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
void put32(uint8_t* p, uint32_t v) {
  p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16);
  p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
}

/* Internet checksum of `len` bytes added to `sum`; returns the folded sum,
 * not yet complemented. */
uint16_t csum16(const uint8_t* p, int len, uint32_t sum) {
  while (len > 1) { sum += (uint32_t)((p[0] << 8) | p[1]); p += 2; len -= 2; }
  if (len) sum += (uint32_t)(p[0] << 8);
  while (sum >> 16) sum = (sum & 0xFFFF) + (sum >> 16);
  return (uint16_t)sum;
}

static uint32_t pseudo_sum(const uint8_t* ip_hdr, int udp_len) {
  uint32_t s = 17 + (uint32_t)udp_len;
  s += get16(ip_hdr + 12) + get16(ip_hdr + 14);
  s += get16(ip_hdr + 16) + get16(ip_hdr + 18);
  return s;
}

int frame_classify(const uint8_t* f, int len, const uint8_t mac[6],
                   const uint8_t ip[4], struct udp_in* u) {
  if (len < ETH_HDR + 20) return F_NONE;
  uint16_t type = get16(f + 12);
  if (type == 0x0806) {
    const uint8_t* a = f + ETH_HDR;
    if (len < ETH_HDR + 28) return F_NONE;
    if (get16(a) != 1 || get16(a + 2) != 0x0800 || a[4] != 6 || a[5] != 4) return F_NONE;
    if (get16(a + 6) != 1) return F_NONE;
    if (memcmp(a + 24, ip, 4) != 0) return F_NONE;
    return F_ARP_REQ;
  }
  if (type != 0x0800) return F_NONE;
  if (memcmp(f, mac, 6) != 0) return F_NONE;
  const uint8_t* h = f + ETH_HDR;
  if (h[0] != 0x45) return F_NONE; /* no options */
  int total = get16(h + 2);
  if (total < 20 || total > len - ETH_HDR) return F_NONE;
  if (get16(h + 6) & 0x3FFF) return F_NONE; /* fragment */
  if (memcmp(h + 16, ip, 4) != 0) return F_NONE;
  if (csum16(h, 20, 0) != 0xFFFF) return F_NONE;
  const uint8_t* p = h + 20;
  int plen = total - 20;
  if (h[9] == 1) {
    if (plen < 8 || p[0] != 8 || p[1] != 0) return F_NONE;
    if (csum16(p, plen, 0) != 0xFFFF) return F_NONE;
    return F_ICMP_ECHO;
  }
  if (h[9] != 17) return F_NONE;
  if (plen < 8) return F_NONE;
  int ulen = get16(p + 4);
  if (ulen < 8 || ulen > plen) return F_NONE;
  if (get16(p + 6) != 0 && csum16(p, ulen, pseudo_sum(h, ulen)) != 0xFFFF) return F_NONE;
  u->payload = p + 8;
  u->plen = ulen - 8;
  u->src_mac = f + 6;
  u->src_ip = h + 12;
  u->sport = get16(p);
  u->dport = get16(p + 2);
  return F_UDP;
}

int build_arp_reply(uint8_t* out, const uint8_t* req, const uint8_t mac[6],
                    const uint8_t ip[4]) {
  const uint8_t* a = req + ETH_HDR;
  memset(out, 0, 60);
  memcpy(out, a + 8, 6);
  memcpy(out + 6, mac, 6);
  put16(out + 12, 0x0806);
  uint8_t* r = out + ETH_HDR;
  put16(r, 1); put16(r + 2, 0x0800); r[4] = 6; r[5] = 4; put16(r + 6, 2);
  memcpy(r + 8, mac, 6);
  memcpy(r + 14, ip, 4);
  memcpy(r + 18, a + 8, 6);
  memcpy(r + 24, a + 14, 4);
  return 60;
}

int build_arp_announce(uint8_t* out, const uint8_t mac[6], const uint8_t ip[4],
                       int len) {
  if (len < 60) len = 60;
  memset(out, 0, (size_t)len);
  memset(out, 0xFF, 6);
  memcpy(out + 6, mac, 6);
  put16(out + 12, 0x0806);
  uint8_t* r = out + ETH_HDR;
  put16(r, 1); put16(r + 2, 0x0800); r[4] = 6; r[5] = 4; put16(r + 6, 1);
  memcpy(r + 8, mac, 6);
  memcpy(r + 14, ip, 4);
  memcpy(r + 24, ip, 4);
  return len;
}

int build_arp_request(uint8_t* out, const uint8_t mac[6], const uint8_t ip[4],
                      const uint8_t target[4]) {
  int len = build_arp_announce(out, mac, ip, 60);
  memcpy(out + ETH_HDR + 24, target, 4);
  return len;
}

int arp_sender(const uint8_t* f, int len, const uint8_t** mac, const uint8_t** ip) {
  const uint8_t* a = f + ETH_HDR;
  if (len < ETH_HDR + 28 || get16(f + 12) != 0x0806) return 0;
  if (get16(a) != 1 || get16(a + 2) != 0x0800 || a[4] != 6 || a[5] != 4) return 0;
  *mac = a + 8;
  *ip = a + 14;
  return 1;
}

int build_icmp_reply(uint8_t* out, const uint8_t* req, int len) {
  int total = get16(req + ETH_HDR + 2);
  int flen = ETH_HDR + total;
  (void)len;
  memcpy(out, req, (size_t)flen);
  memcpy(out, req + 6, 6);
  memcpy(out + 6, req, 6);
  uint8_t* h = out + ETH_HDR;
  memcpy(h + 12, req + ETH_HDR + 16, 4);
  memcpy(h + 16, req + ETH_HDR + 12, 4);
  uint8_t* p = h + 20;
  p[0] = 0;
  p[2] = p[3] = 0;
  put16(p + 2, (uint16_t)~csum16(p, total - 20, 0));
  if (flen < 60) { memset(out + flen, 0, (size_t)(60 - flen)); flen = 60; }
  return flen;
}

int build_udp(uint8_t* out, const uint8_t mac[6], const uint8_t ip[4],
              const uint8_t* dst_mac, const uint8_t* dst_ip, uint16_t sport,
              uint16_t dport, const uint8_t* payload, int plen) {
  static uint16_t ident;
  memcpy(out, dst_mac, 6);
  memcpy(out + 6, mac, 6);
  put16(out + 12, 0x0800);
  uint8_t* h = out + ETH_HDR;
  h[0] = 0x45; h[1] = 0;
  put16(h + 2, (uint16_t)(28 + plen));
  put16(h + 4, ident++);
  put16(h + 6, 0x4000);
  h[8] = 64; h[9] = 17;
  put16(h + 10, 0);
  memcpy(h + 12, ip, 4);
  memcpy(h + 16, dst_ip, 4);
  put16(h + 10, (uint16_t)~csum16(h, 20, 0));
  uint8_t* p = h + 20;
  put16(p, sport); put16(p + 2, dport);
  put16(p + 4, (uint16_t)(8 + plen));
  put16(p + 6, 0);
  if (payload) memcpy(p + 8, payload, (size_t)plen);
  int flen = UDP_PAYLOAD + plen;
  if (flen < 60) { memset(out + flen, 0, (size_t)(60 - flen)); flen = 60; }
  return flen;
}

int build_discard(uint8_t* out, const uint8_t mac[6], const uint8_t ip[4], int plen) {
  static const uint8_t dst[6] = {0x01, 0x80, 0xC2, 0x00, 0x00, 0x01};
  static const uint8_t nowhere[4] = {0, 0, 0, 0};
  int len = build_udp(out, mac, ip, dst, nowhere, 9, 9, 0, 0);
  if (plen > 0) {
    memset(out + UDP_PAYLOAD, 0, (size_t)plen);
    out[ETH_HDR + 3] = (uint8_t)(28 + plen);
    out[UDP_OFF + 5] = (uint8_t)(8 + plen);
    if (UDP_PAYLOAD + plen > len) len = UDP_PAYLOAD + plen;
  }
  ip_set_ttl(out, 1);
  udp_finish(out);
  return len;
}

void ip_set_ttl(uint8_t* frame, uint8_t ttl) {
  uint8_t* h = frame + ETH_HDR;
  h[8] = ttl;
  put16(h + 10, 0);
  put16(h + 10, (uint16_t)~csum16(h, 20, 0));
}

void udp_finish(uint8_t* frame) {
  uint8_t* h = frame + ETH_HDR;
  uint8_t* p = h + 20;
  int ulen = get16(p + 4);
  put16(p + 6, 0);
  uint16_t c = (uint16_t)~csum16(p, ulen, pseudo_sum(h, ulen));
  put16(p + 6, c ? c : 0xFFFF);
}

int vlan_id(const uint8_t* f, int len) {
  if (len < ETH_HDR + VLAN_TAG || get16(f + 12) != 0x8100) return -1;
  return get16(f + 14) & 0x0FFF;
}

int vlan_strip(uint8_t* out, const uint8_t* f, int len) {
  memcpy(out, f, 12);
  memcpy(out + 12, f + 12 + VLAN_TAG, (size_t)(len - 12 - VLAN_TAG));
  return len - VLAN_TAG;
}

uint8_t* vlan_push(uint8_t* f, int vid) {
  /* the two addresses move down, lowest byte first */
  for (int i = 0; i < 12; i++) f[i - VLAN_TAG] = f[i];
  f[8] = 0x81;
  f[9] = 0x00;
  f[10] = (uint8_t)(vid >> 8 & 0x0F);
  f[11] = (uint8_t)vid;
  return f - VLAN_TAG;
}
