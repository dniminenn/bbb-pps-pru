// SPDX-License-Identifier: MIT-0
// The arithmetic of the CPSW and PHY setup, kept apart from register access
// so the host tests can check it.
#pragma once
#include <stdint.h>

/* ALE table words: w[0] bits 31:0, w[1] bits 63:32, w[2] bits 71:64 (14.3.2.7.1) */
void ale_ucast(uint32_t w[3], const uint8_t mac[6], int port);
void ale_mcast(uint32_t w[3], const uint8_t mac[6], int port_mask, int super);

/* MAC_ID0_LO/HI (9.3.1.24) to an address, first octet on the wire first */
void mac_from_id(uint8_t mac[6], uint32_t lo, uint32_t hi);
/* nonzero, not multicast */
int mac_usable(const uint8_t mac[6]);
/* Port source address registers P1_SA_LO/HI (14.5.6.24) */
void mac_to_sa(const uint8_t mac[6], uint32_t* lo, uint32_t* hi);

/* Clause 22 autonegotiation result from advertisement and partner ability:
 * returns 100, 10, or 0 when the partner advertised nothing (parallel
 * detection, which is half duplex). */
int phy_resolve(uint16_t anar, uint16_t anlpar, int* full);

/* WDT_WLDR for a period of `s` seconds of the 32768 Hz clock, prescaler off */
uint32_t wdt_load(uint32_t s);
