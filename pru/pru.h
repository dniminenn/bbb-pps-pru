// SPDX-License-Identifier: MIT-0
// PRU-ICSS bring-up and access from the ARM: clocks, reset, pads, program
// load and start, and the PRU0/PRU1 shared-memory interfaces at their fixed
// addresses. Timeouts are counts of device reads: no time base is assumed.
#pragma once
#include "pru_abi.h"
#include "pru_proto.h"
#include "pru_time.h"
#include <stdint.h>

enum {
  PRU_E_CLKSEL = 1,  /* PRU-ICSS OCP clock mux would not go to L3F */
  PRU_E_CLOCK,       /* module never became functional */
  PRU_E_HALT,        /* a core did not stop */
  PRU_E_MWAIT,       /* OCP master port stayed in standby */
  PRU_E_IMAGE,       /* image larger than the instruction RAM */
  PRU_E_PRU0,        /* PRU0 never wrote its magic or never counted */
  PRU_E_PRU1,        /* PRU1 never wrote its magic or never counted */
  PRU_E_OCP,         /* PRU1 reports its OCP master port not ready */
  PRU_E_PING,        /* the mailbox did not answer */
};

/* Pads, clocks, reset pulse (the eCAP timebase restarts at 0), both programs
 * loaded and started, both checked alive. 0 or -PRU_E_*. Call once, after
 * fw hw_init() (L4 fast domain awake), before anything below. */
int pru_init(void);

/* Halts one core (0 or 1), reloads its program, clears its data RAM, starts it.
 * The eCAP keeps counting. 0 or -PRU_E_*. */
int pru_reload(int core);

/* eCAP TSCTR as the ARM reads it over L4 (hundreds of ns late; for references) */
uint32_t pru_tsctr(void);

int pru_pps(struct pru_pps* p);
int pru_tcxo(struct pru_tcxo* t);
uint32_t pru_alive(int core);

/* 0 if a request is still in flight, else its sequence number */
uint32_t pru_fire(uint32_t target, uint32_t addr, uint32_t value, int readback);
uint32_t pru_bridge(void);
uint32_t pru_ping(void);
int pru_poll(uint32_t seq, struct pru_res* r);
void pru_abort(uint32_t seq);
