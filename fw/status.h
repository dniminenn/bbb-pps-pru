// SPDX-License-Identifier: MIT-0
// How far the firmware got, in RTC scratch registers that survive a warm reset,
// so Linux can read it after a failed boot.
//   SCRATCH0: STATUS_MAGIC << 16 | stage. The boot hook reads it: a stage
//             without STATUS_AGAIN, left by a run that ended, gets Linux.
//             0x5AFEB007 arms the one-shot trial hook: never write that.
//   SCRATCH1: detail (an error code, or the return address of a fault)
//   SCRATCH2: U-Boot's boot counter. Never written here.
#pragma once
#include <stdint.h>

#define STATUS_MAGIC 0xB4E7u
#define STATUS_AGAIN 0x100u    /* in the stage: this image worked, boot it again */
#define BOOT_LINUX 0x11B0B007u /* SCRATCH0: the hook boots Linux once */

enum {
  ST_ENTRY = 0x01,     /* C code reached, RTC clock on */
  ST_CLOCKS = 0x02,    /* control module, timer, L4 domains */
  ST_WDT = 0x03,       /* WDT1 armed; detail: timeout in s */
  ST_PINMUX = 0x04,
  ST_CPSW_CLK = 0x05,
  ST_CPSW_RESET = 0x06,
  ST_ALE = 0x07,
  ST_CPDMA = 0x08,
  ST_MDIO = 0x09,      /* detail: MDIOALIVE */
  ST_PHY = 0x0A,       /* detail: PHY address << 24 | id low 16 bits */
  ST_RUNNING = 0x10,   /* main loop, Ethernet up, waiting for link */
  ST_LINK = 0x11,      /* detail: speed in Mb/s << 1 | full duplex */
  ST_SERVING = 0x12,   /* a frame for this address arrived */
  ST_NET_FAIL = 0x20,  /* detail: stage << 16 | error */
  ST_CMD_RESET = 0x30,
  ST_CMD_WDT_STOP = 0x31,
  ST_IDLE_RESET = 0x32,
  ST_NET_RESET = 0x33,
  ST_PEER_RESET = 0x34, /* nobody spoke to this address; detail: uptime in s */
  ST_FAULT = 0xE0,     /* | exception kind; detail: lr of the exception */
};

enum { FAULT_RESET = 0, FAULT_UNDEF, FAULT_SVC, FAULT_PABT, FAULT_DABT, FAULT_IRQ, FAULT_FIQ };

static inline uint32_t status_word(uint32_t stage) { return STATUS_MAGIC << 16 | (stage & 0xFFFFu); }
static inline int status_valid(uint32_t w) { return (w >> 16) == STATUS_MAGIC; }

/* Turns the RTC's clock on and keeps what was there (normally the hook's mark). */
void status_init(void);
void status_set(uint32_t stage, uint32_t detail);
/* Every mark of this run from now on carries STATUS_AGAIN. */
void status_again(void);
/* Leave BOOT_LINUX; the caller resets. */
void status_linux(void);
/* From an exception: does nothing unless status_init() has run. */
void status_fault(uint32_t kind, uint32_t lr);
extern uint32_t status_prev0, status_prev1;
/* vectors.S: record the exception and warm-reset */
__attribute__((noreturn)) void fault(uint32_t kind, uint32_t addr);
