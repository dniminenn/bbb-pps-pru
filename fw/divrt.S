// SPDX-License-Identifier: MIT-0
// The run-time ABI's division entry points (ARM IHI 0043, 4.3.1), on div.c.
// Quotient in r0 (r0:r1), remainder in r1 (r2:r3).
    .syntax unified
    .arm
    .text

    .macro div32 name, also, impl
    .global \name
    .global \also
    .type \name, %function
    .type \also, %function
\name:
\also:
    push  {r2, lr}          @ r2's slot receives the remainder
    mov   r2, sp
    bl    \impl
    pop   {r1, pc}
    .endm

    .macro div64 name, impl
    .global \name
    .type \name, %function
\name:
    push  {r4, lr}
    sub   sp, sp, #16       @ [sp] the fifth argument, [sp+8] the remainder
    add   r12, sp, #8
    str   r12, [sp]
    bl    \impl
    ldr   r2, [sp, #8]
    ldr   r3, [sp, #12]
    add   sp, sp, #16
    pop   {r4, pc}
    .endm

    div32 __aeabi_uidivmod, __aeabi_uidiv, div_u32
    div32 __aeabi_idivmod, __aeabi_idiv, div_s32
    div64 __aeabi_uldivmod, div_u64
    div64 __aeabi_ldivmod, div_s64
