// SPDX-License-Identifier: MIT-0
// Ethernet, ARP, IPv4, ICMP echo and UDP packet handling. Pure functions.
#pragma once
#include <stdint.h>

enum { F_NONE = 0, F_ARP_REQ, F_ICMP_ECHO, F_UDP };

struct udp_in {
  const uint8_t* payload;
  int plen;
  const uint8_t* src_mac;
  const uint8_t* src_ip;
  uint16_t sport, dport;
};

#define ETH_HDR 14
#define VLAN_TAG 4
#define UDP_OFF (ETH_HDR + 20)
#define UDP_PAYLOAD (UDP_OFF + 8)

uint16_t csum16(const uint8_t* p, int len, uint32_t sum);
int frame_classify(const uint8_t* f, int len, const uint8_t mac[6],
                   const uint8_t ip[4], struct udp_in* u);
int build_arp_reply(uint8_t* out, const uint8_t* req, const uint8_t mac[6],
                    const uint8_t ip[4]);
/* Gratuitous ARP, padded with zeros to `len` bytes on the wire (60 minimum). */
int build_arp_announce(uint8_t* out, const uint8_t mac[6], const uint8_t ip[4],
                       int len);
/* Asks who has `target`. */
int build_arp_request(uint8_t* out, const uint8_t mac[6], const uint8_t ip[4],
                      const uint8_t target[4]);
/* The sender's addresses in an ARP packet for Ethernet and IPv4: 1, or 0 if it is not one. */
int arp_sender(const uint8_t* f, int len, const uint8_t** mac, const uint8_t** ip);
int build_icmp_reply(uint8_t* out, const uint8_t* req, int len);
/* Returns the frame length. The UDP checksum is left for udp_finish(). */
int build_udp(uint8_t* out, const uint8_t mac[6], const uint8_t ip[4],
              const uint8_t* dst_mac, const uint8_t* dst_ip, uint16_t sport,
              uint16_t dport, const uint8_t* payload, int plen);
void udp_finish(uint8_t* frame);
/* A UDP frame with plen zero bytes to the MAC control address, which a bridge
 * never forwards: sent only for its transmit time stamp. Checksum set. */
int build_discard(uint8_t* out, const uint8_t mac[6], const uint8_t ip[4], int plen);
/* Change the hop limit of a frame from build_udp(). */
void ip_set_ttl(uint8_t* frame, uint8_t ttl);

void put32(uint8_t* p, uint32_t v);
/* The VLAN of a tagged frame, -1 for an untagged one. */
int vlan_id(const uint8_t* f, int len);
/* Copies a tagged frame to `out` without its tag; returns the new length. */
int vlan_strip(uint8_t* out, const uint8_t* f, int len);
/* Tags a frame that has VLAN_TAG bytes of room in front of it: returns where
 * it starts now. It is VLAN_TAG longer. */
uint8_t* vlan_push(uint8_t* f, int vid);
