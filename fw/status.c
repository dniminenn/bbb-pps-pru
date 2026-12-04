// SPDX-License-Identifier: MIT-0
#include "status.h"
#include "hw.h"
#include "reg.h"

uint32_t status_prev0, status_prev1;
static volatile int ready;
static volatile uint32_t again;

static void put(uint32_t w0, uint32_t w1) {
  RTC_KICK0R = RTC_KICK0_KEY;
  RTC_KICK1R = RTC_KICK1_KEY;
  RTC_SCRATCH1 = w1;
  RTC_SCRATCH0 = w0;
  /* any other value relocks the registers (20.3.3.5.3) */
  RTC_KICK0R = 0;
}

void status_init(void) {
  hw_domain_wake(&CM_RTC_CLKSTCTRL);
  if (hw_module_enable(&CM_RTC_RTC_CLKCTRL) != 0) return;
  status_prev0 = RTC_SCRATCH0;
  status_prev1 = RTC_SCRATCH1;
  ready = 1;
  put(status_word(ST_ENTRY), 0);
}

void status_set(uint32_t stage, uint32_t detail) {
  if (ready) put(status_word(stage | again), detail);
}

void status_again(void) { again = STATUS_AGAIN; }

void status_linux(void) {
  if (ready) put(BOOT_LINUX, RTC_SCRATCH0);
}

void status_fault(uint32_t kind, uint32_t lr) {
  if (ready) put(status_word(ST_FAULT | (kind & 0xF) | again), lr);
}

/* Called by vectors.S for every exception; a second one on the way resets at once. */
void fault(uint32_t kind, uint32_t addr) {
  static volatile int in_fault;
  if (!in_fault) {
    in_fault = 1;
    status_fault(kind, addr);
  }
  hw_warm_reset();
}
