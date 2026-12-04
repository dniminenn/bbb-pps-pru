// SPDX-License-Identifier: MIT-0
#pragma once
#include "reg.h"
#include <stdint.h>

/* MODULEMODE enable, then wait for IDLEST functional. 0, or -1 on timeout. */
int hw_module_enable(volatile uint32_t* clkctrl);
void hw_domain_wake(volatile uint32_t* clkstctrl);

/* Control module, interconnect domains and DMTIMER2 as the time base.
 * 0, or a negative step number. */
int hw_init(void);
extern uint32_t tick_hz; /* DMTIMER2 rate: the crystal, from SYSBOOT[15:14] */
static inline uint32_t ticks(void) { return TMR_TCRR; }
void delay_us(uint32_t us);

int wdt_start(uint32_t seconds);
void wdt_feed(void);

/* pads and GMII_SEL for port 1 in MII mode with MDIO */
void hw_pinmux_mii(void);
void hw_mac_id(uint32_t* lo, uint32_t* hi);

__attribute__((noreturn)) void hw_warm_reset(void);
