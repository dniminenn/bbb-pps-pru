// SPDX-License-Identifier: MIT-0
// Entry from vectors.S offset 0: whatever the MMU and caches were, leave with the MMU
// and data cache off (descriptors and buffers then need no cache upkeep), the
// instruction cache on, our vectors in VBAR, a stack per mode and a zero bss.

    .syntax unified
    .arm
    .section .text.start, "ax"
    .global _start
_start:
    cpsid   aif
    cps     #0x13                   // SVC
    mrc     p15, 0, r4, c1, c0, 0   // SCTLR
    bic     r0, r4, #(1 << 2)       // data cache off first: nothing new is allocated
    mcr     p15, 0, r0, c1, c0, 0
    isb
    ands    r0, r4, #(1 << 2)       // it was on: clean as well as invalidate
    bl      dcache_all
    mrc     p15, 0, r0, c1, c0, 0
    bic     r0, r0, #(1 << 0)       // M
    bic     r0, r0, #(1 << 1)       // A
    bic     r0, r0, #(1 << 11)      // Z
    bic     r0, r0, #(1 << 12)      // I
    bic     r0, r0, #(1 << 13)      // V: vectors from VBAR
    mcr     p15, 0, r0, c1, c0, 0
    isb
    mov     r1, #0
    mcr     p15, 0, r1, c7, c5, 0   // ICIALLU
    mcr     p15, 0, r1, c7, c5, 6   // BPIALL
    mcr     p15, 0, r1, c8, c7, 0   // TLBIALL
    dsb
    isb
    orr     r0, r0, #(1 << 12)      // instruction cache and branch prediction are
    orr     r0, r0, #(1 << 11)      // safe with the MMU off
    mcr     p15, 0, r0, c1, c0, 0
    isb

    ldr     r0, =_vectors
    mcr     p15, 0, r0, c12, c0, 0  // VBAR
    isb

    ldr     r0, =_fault_stack_top
    cps     #0x17                   // abort
    mov     sp, r0
    cps     #0x1B                   // undefined
    mov     sp, r0
    cps     #0x12                   // IRQ
    mov     sp, r0
    cps     #0x11                   // FIQ
    mov     sp, r0
    cps     #0x13
    ldr     sp, =_stack_top

    ldr     r0, =_bss_start
    ldr     r1, =_bss_end
    mov     r2, #0
1:  cmp     r0, r1
    strlo   r2, [r0], #4
    blo     1b

    cpsie   a                       // imprecise aborts (a write to an unclocked module) now fault
    bl      fw_main
    mov     r0, #0
    mov     r1, lr
    b       fault_entry

// Clean (r0 != 0) or only invalidate (r0 == 0) every data and unified cache
// up to the level of coherency, by set and way. Uses no memory: no stack yet.
dcache_all:
    mrc     p15, 1, r1, c0, c0, 1   // CLIDR
    ands    r3, r1, #0x07000000
    mov     r3, r3, lsr #23         // LoC * 2
    beq     5f
    mov     r10, #0                 // level * 2, as CSSELR wants it
1:  add     r2, r10, r10, lsr #1    // level * 3
    mov     r6, r1, lsr r2
    and     r6, r6, #7              // cache type at this level
    cmp     r6, #2
    blt     4f                      // no data cache here
    mcr     p15, 2, r10, c0, c0, 0  // CSSELR
    isb
    mrc     p15, 1, r6, c0, c0, 0   // CCSIDR
    and     r2, r6, #7
    add     r2, r2, #4              // log2 of the line size in bytes
    movw    r4, #0x3FF
    ands    r4, r4, r6, lsr #3      // ways - 1
    clz     r5, r4                  // position of the way field
    movw    r7, #0x7FFF
    ands    r7, r7, r6, lsr #13     // sets - 1
2:  mov     r9, r4
3:  orr     r11, r10, r9, lsl r5
    orr     r11, r11, r7, lsl r2
    cmp     r0, #0
    mcrne   p15, 0, r11, c7, c14, 2 // DCCISW
    mcreq   p15, 0, r11, c7, c6, 2  // DCISW
    subs    r9, r9, #1
    bge     3b
    subs    r7, r7, #1
    bge     2b
4:  add     r10, r10, #2
    cmp     r3, r10
    bgt     1b
5:  mov     r10, #0
    mcr     p15, 2, r10, c0, c0, 0
    dsb
    isb
    bx      lr
    .ltorg
