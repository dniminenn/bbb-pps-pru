// SPDX-License-Identifier: MIT-0
#include "eth.h"

/* the 48-bit address field, mac[0] in bits 47:40 so that bit 40 is the group bit */
static void ale_addr(uint32_t w[3], const uint8_t mac[6]) {
  w[0] = (uint32_t)mac[2] << 24 | (uint32_t)mac[3] << 16 | (uint32_t)mac[4] << 8 | mac[5];
  w[1] = (uint32_t)mac[0] << 8 | mac[1];
  w[2] = 0;
}

void ale_ucast(uint32_t w[3], const uint8_t mac[6], int port) {
  ale_addr(w, mac);
  w[1] |= 1u << 28;                        /* entry type 01, unicast type 00: not ageable */
  w[2] |= ((uint32_t)port & 3) << 2;       /* port number, bits 67:66 */
}

void ale_mcast(uint32_t w[3], const uint8_t mac[6], int port_mask, int super) {
  ale_addr(w, mac);
  w[1] |= 1u << 28;                        /* entry type 01 */
  w[1] |= 3u << 30;                        /* forward state 11: forwarding */
  w[2] |= ((uint32_t)port_mask & 7) << 2;  /* port mask, bits 68:66 */
  if (super) w[2] |= 1u << 1;              /* bit 65 */
}

void mac_from_id(uint8_t mac[6], uint32_t lo, uint32_t hi) {
  mac[0] = (uint8_t)hi;
  mac[1] = (uint8_t)(hi >> 8);
  mac[2] = (uint8_t)(hi >> 16);
  mac[3] = (uint8_t)(hi >> 24);
  mac[4] = (uint8_t)lo;
  mac[5] = (uint8_t)(lo >> 8);
}

int mac_usable(const uint8_t mac[6]) {
  if (mac[0] & 1) return 0;
  for (int i = 0; i < 6; i++)
    if (mac[i]) return 1;
  return 0;
}

void mac_to_sa(const uint8_t mac[6], uint32_t* lo, uint32_t* hi) {
  *hi = (uint32_t)mac[3] << 24 | (uint32_t)mac[2] << 16 | (uint32_t)mac[1] << 8 | mac[0];
  *lo = (uint32_t)mac[5] << 8 | mac[4];
}

int phy_resolve(uint16_t anar, uint16_t anlpar, int* full) {
  uint16_t c = anar & anlpar;
  *full = 0;
  if (c & 0x0100) { *full = 1; return 100; }
  if (c & 0x0080) return 100;
  if (c & 0x0040) { *full = 1; return 10; }
  if (c & 0x0020) return 10;
  return 0;
}

uint32_t wdt_load(uint32_t s) { return 0u - s * 32768u; }
