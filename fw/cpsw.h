// SPDX-License-Identifier: MIT-0
// CPSW port 1 with the board's PHY, polled: one receive ring and one
// transmit descriptor on CPDMA channel 0. No interrupts.
#pragma once
#include <stdint.h>

#define CPSW_BUF 1536 /* one buffer holds a whole frame */

struct link {
  int up, speed, full;
};

/* Reset and configure the subsystem, find the PHY and start autonegotiation.
 * Returns 0, or a status stage << 16 | step on failure. */
uint32_t cpsw_init(const uint8_t mac[6]);
/* Read the PHY. Returns 1 when the link state changed; the MAC follows it. */
int cpsw_link_poll(struct link* l);
/* Negotiate the link again; it drops for a few seconds. */
void cpsw_link_restart(void);
int cpsw_phy_addr(void);
uint32_t cpsw_phy_id(void);

/* The next received frame, in place. Returns its length, 0 when the ring is
 * empty, -1 for a frame with errors. Every nonzero return is followed by
 * cpsw_rx_done() before the next cpsw_rx(). */
int cpsw_rx(const uint8_t** frame);
void cpsw_rx_done(void);
/* Send a frame (at least 60 bytes) and wait until the DMA is done with it.
 * 0, or -1 if it did not complete. */
int cpsw_tx(const uint8_t* frame, int len);
/* The same in steps, for a start timed by PRU1: cpsw_tx_arm() returns the
 * value (0: cannot send) whose write to the register at cpsw_tx_hdp_addr()
 * starts the frame; cpsw_tx_go() is that write; then cpsw_tx_wait(). */
uint32_t cpsw_tx_arm(const uint8_t* frame, int len);
/* Whether frames are sent from on-chip RAM. */
int cpsw_tx_onchip(void);
uint32_t cpsw_tx_hdp_addr(void);
void cpsw_tx_go(uint32_t d);
int cpsw_tx_wait(void);
