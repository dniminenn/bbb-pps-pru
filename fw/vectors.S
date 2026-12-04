// SPDX-License-Identifier: MIT-0
// The image starts here: U-Boot's go enters at offset 0, and the boot hook
// will not jump unless the word at offset 0x20 is BOOT_MAGIC. Every exception
// ends in fault(kind, address), which records it and warm-resets the board.

    .syntax unified
    .arm
    .section .text.vectors, "ax"
    .balign 32                      // VBAR ignores the low five bits
    .global _vectors
_vectors:
    b       _start                  // also the entry point; reset itself goes to ROM
    b       v_undef
    b       v_svc
    b       v_pabt
    b       v_dabt
    b       v_reset
    b       v_irq
    b       v_fiq
    .word   0x31544242              // offset 0x20: BOOT_MAGIC, "BBT1"

// r1: the instruction that faulted, or that was interrupted
v_reset:
    mov     r0, #0
    mov     r1, lr
    b       fault_entry
v_undef:
    mov     r0, #1
    sub     r1, lr, #4
    b       fault_entry
v_svc:
    mov     r0, #2
    sub     r1, lr, #4
    b       fault_entry
v_pabt:
    mov     r0, #3
    sub     r1, lr, #4
    b       fault_entry
v_dabt:
    mov     r0, #4
    sub     r1, lr, #8
    b       fault_entry
v_irq:
    mov     r0, #5
    sub     r1, lr, #4
    b       fault_entry
v_fiq:
    mov     r0, #6
    sub     r1, lr, #4
    b       fault_entry

    .global fault_entry
fault_entry:
    cpsid   aif
    ldr     sp, =_fault_stack_top
    bl      fault
1:  b       1b
    .ltorg
