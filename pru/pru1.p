// SPDX-License-Identifier: MIT-0
// PRU1: command mailbox. One request at a time: the ARM writes OP and ARG*,
// then REQ = ACK + 1; PRU1 writes RES*, STATUS, then ACK = REQ.
// fire: the write is issued P1_FIRE_LEAD + d cycles after the TSCTR read
// that timed it, d = target - read - P1_FIRE_LEAD, so it always lands on the
// same tick relative to the target. Between that read and the write there
// must be only single-cycle instructions: no memory access, no new branch.
// Registers: r1 data RAM base (0), r2 alive, r3 last ACK, r4 REQ, r5 op,
// r6 target, r7 address, r8 value, r9 flags, r10-r13 results, r15 status,
// r16-r18 scratch, r20 delay.

#include "pru_abi.h"

.origin 0
.entrypoint start

start:
    LDI   r1, 0
    // OCP master port on: CPSW accesses stall until STANDBY_INIT is clear
    LBCO  r16, C4, CFG_SYSCFG, 4
    CLR   r16, r16, SYSCFG_STANDBY_INIT_BIT
    SBCO  r16, C4, CFG_SYSCFG, 4
    LDI   r17, P1_MWAIT_ITERS
mw:
    LBCO  r16, C4, CFG_SYSCFG, 4
    QBBC  mw_ok, r16, SYSCFG_SUB_MWAIT_BIT
    SUB   r17, r17, 1
    QBNE  mw, r17, 0
    LDI   r18, 0
    QBA   mw_done
mw_ok:
    LDI   r18, 1
mw_done:
    SBBO  r18, r1, P1_OCP_OK, 4
    LBBO  r3, r1, P1_ACK, 4
    LDI   r2, 0
    LDI   r16, PRU_ABI_VERSION
    SBBO  r16, r1, P1_ABI, 4
    MOV   r16, P1_MAGIC_VAL
    SBBO  r16, r1, P1_MAGIC, 4

idle:
    ADD   r2, r2, 1
    SBBO  r2, r1, P1_ALIVE, 4
    LBBO  r4, r1, P1_REQ, 4
    QBEQ  idle, r4, r3
    LBBO  r5, r1, P1_OP, 20
    LDI   r10, 0
    LDI   r11, 0
    LDI   r12, 0
    LDI   r13, 0
    QBEQ  fire, r5, P1_OP_FIRE
    QBEQ  bridge, r5, P1_OP_BRIDGE
    LDI   r15, P1_ST_OK
    QBEQ  done, r5, P1_OP_PING
    LDI   r15, P1_ST_BADOP
    QBA   done

fire:
    ADD   r2, r2, 1
    SBBO  r2, r1, P1_ALIVE, 4
    LBBO  r16, r1, P1_ABORT, 4
    QBEQ  aborted, r16, r4
    LBCO  r10, C3, ECAP_TSCTR, 4
    SUB   r20, r6, r10
    QBBS  missed, r20, 31
    QBLT  fire, r20, P1_FIRE_COARSE
    // timed from the read above: 8 cycles + d to the write
    SUB   r20, r20, P1_FIRE_LEAD
    QBBS  missed, r20, 31
    QBBC  f_even, r20, 0
    MOV   r16, r16
f_even:
    LSR   r20, r20, 1
    QBEQ  f_go, r20, 0
f_dl:
    SUB   r20, r20, 1
    QBNE  f_dl, r20, 0
f_go:
    SBBO  r8, r7, 0, 4
    LBCO  r11, C3, ECAP_TSCTR, 4
    QBBC  f_ok, r9, P1_FL_READBACK_BIT
    LBBO  r13, r7, 0, 4
    LBCO  r12, C3, ECAP_TSCTR, 4
f_ok:
    LDI   r15, P1_ST_OK
    QBA   done
missed:
    LDI   r15, P1_ST_MISSED
    QBA   done
aborted:
    LDI   r15, P1_ST_ABORTED
    QBA   done

// t1, push, t2, read CPTS back (completes after the push reached it), t3
bridge:
    MOV   r17, CPTS_BASE
    LDI   r18, 1
    LBCO  r10, C3, ECAP_TSCTR, 4
    SBBO  r18, r17, CPTS_TS_PUSH, 4
    LBCO  r11, C3, ECAP_TSCTR, 4
    LBBO  r13, r17, CPTS_CONTROL, 4
    LBCO  r12, C3, ECAP_TSCTR, 4
    LDI   r15, P1_ST_OK

done:
    SBBO  r10, r1, P1_RES0, 16
    SBBO  r15, r1, P1_STATUS, 4
    SBBO  r4, r1, P1_ACK, 4
    MOV   r3, r4
    QBA   idle
