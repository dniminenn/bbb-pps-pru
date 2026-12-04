/* Loaded and entered by U-Boot "go" at 0x84000000; every exception ends in a warm reset. */
#include "bb.h"

    .syntax unified
    .arm
    .section .vectors, "ax"
    .global _vectors
_vectors:
    b   _start
    b   exc_und
    b   exc_svc
    b   exc_pabt
    b   exc_dabt
    b   exc_unused
    b   exc_irq
    b   exc_fiq
    .word BB_IMAGE_MAGIC        /* offset 0x20, checked by the hook before go */
    .word BB_IMAGE_KIND

    .text
    .global _start
_start:
    cpsid   aif
    ldr     sp, =__stack_top
    ldr     r0, =_vectors
    mcr     p15, 0, r0, c12, c0, 0          /* VBAR */
    mrc     p15, 0, r0, c1, c0, 0
    bic     r0, r0, #(1 << 13)              /* SCTLR.V = 0: use VBAR */
    mcr     p15, 0, r0, c1, c0, 0
    isb
    ldr     r0, =__bss_start
    ldr     r1, =__bss_end
    mov     r2, #0
1:  cmp     r0, r1
    strlo   r2, [r0], #4
    blo     1b
    bl      bb_main
    b       bb_warm_reset

exc_und:    mov r4, #1
            b   exc_common
exc_svc:    mov r4, #2
            b   exc_common
exc_pabt:   mov r4, #3
            b   exc_common
exc_dabt:   mov r4, #4
            b   exc_common
exc_unused: mov r4, #5
            b   exc_common
exc_irq:    mov r4, #6
            b   exc_common
exc_fiq:    mov r4, #7
            b   exc_common

/* No stack use: record the exception code in SCRATCH0[19:16], then reset. */
exc_common:
    cpsid   aif
    ldr     r0, =RTC_BASE
    ldr     r1, =RTC_KICK0_KEY
    str     r1, [r0, #RTC_KICK0]
    ldr     r1, =RTC_KICK1_KEY
    str     r1, [r0, #RTC_KICK1]
    ldr     r1, [r0, #RTC_SCRATCH0]
    lsr     r2, r1, #24
    cmp     r2, #BB_TAG
    movne   r1, #(BB_TAG << 24)
    bic     r1, r1, #(0xf << 16)
    orr     r1, r1, r4, lsl #16
    str     r1, [r0, #RTC_SCRATCH0]
    dsb
    /* fall through */

    .global bb_warm_reset
bb_warm_reset:
    cpsid   aif
    ldr     r0, =PRM_RSTCTRL
    mov     r1, #1                          /* RST_GLOBAL_WARM_SW */
    str     r1, [r0]
    dsb
1:  wfi
    b       1b

    .ltorg
