// SPDX-License-Identifier: MIT-0
// PRU0: PPS capture publisher and DS3231 32 kHz falling-edge counter.
// The PPS edge is latched by the eCAP in silicon; this only copies CAP1 out.
// A falling edge is taken only in `armed`, a 3-cycle loop that does nothing
// else, so the edge-to-TSCTR latency never depends on PPS servicing.
// Registers: r1 data RAM base (0), r2 ECFLG, r3 TSCTR at edge, r4 edges,
// r5 snapshot mask, r6 timeouts, r7 PPS seq, r8 PPS count, r9 CAP1, r10 alive,
// r11 loop counter, r12 return address, r13 32 kHz seq, r14 scratch,
// r15 TSCTR at PPS service, r16 glitches.

#include "pru_abi.h"

.origin 0
.entrypoint start

start:
    LDI   r1, 0
    // never writes TSCTR: a restarted PRU0 keeps the running timebase
    MOV   r14, ECAP_ECCTL1_VAL
    SBCO  r14.w0, C3, ECAP_ECCTL1, 2
    MOV   r14, ECAP_ECCTL2_VAL
    SBCO  r14.w0, C3, ECAP_ECCTL2, 2
    LDI   r14, 0xFF
    SBCO  r14.w0, C3, ECAP_ECCLR, 2
    LDI   r4, 0
    LDI   r5, P0_SNAP_EDGES - 1
    LDI   r6, 0
    LDI   r7, 0
    LDI   r8, 0
    LDI   r10, 0
    LDI   r13, 0
    LDI   r16, 0
    LDI   r14, PRU_ABI_VERSION
    SBBO  r14, r1, P0_ABI, 4
    MOV   r14, P0_MAGIC_VAL
    SBBO  r14, r1, P0_MAGIC, 4
    QBBS  rose, r31, 16

// pin low: wait for the rise, serving the PPS
wait_high:
    QBBS  rose, r31, 16
    LBCO  r2.w0, C3, ECAP_ECFLG, 2
    QBBC  wh_n, r2, ECAP_CEVT1_BIT
    JAL   r12.w0, pps
wh_n:
    ADD   r10, r10, 1
    SBBO  r10, r1, P0_ALIVE, 4
    QBA   wait_high

// the rise is a slow RC ramp: ignore the pin for a while, then insist it is high
rose:
    LDI   r11, P0_BLANK_ITERS
blank:
    LBCO  r2.w0, C3, ECAP_ECFLG, 2
    QBBC  bl_n, r2, ECAP_CEVT1_BIT
    JAL   r12.w0, pps
bl_n:
    ADD   r10, r10, 1
    SBBO  r10, r1, P0_ALIVE, 4
    SUB   r11, r11, 1
    QBNE  blank, r11, 0
    QBBS  arm, r31, 16
    ADD   r16, r16, 1
    QBA   wait_high

// pin high: nothing but the pin is looked at until it falls
arm:
    LDI   r11, P0_ARM_ITERS
armed:
    QBBC  fell, r31, 16
    SUB   r11, r11, 1
    QBNE  armed, r11, 0
    // no fall for 123 us: serve the PPS while waiting; tmo marks the slower edge
    ADD   r6, r6, 1
stuck:
    QBBC  fell, r31, 16
    LBCO  r2.w0, C3, ECAP_ECFLG, 2
    QBBC  st_n, r2, ECAP_CEVT1_BIT
    JAL   r12.w0, pps
st_n:
    ADD   r10, r10, 1
    SBBO  r10, r1, P0_ALIVE, 4
    QBA   stuck

fell:
    LBCO  r3, C3, ECAP_TSCTR, 4
    ADD   r4, r4, 1
    AND   r14, r4, r5
    QBNE  wait_high, r14, 0
    ADD   r13, r13, 1
    SBBO  r13, r1, P0_TC_SEQ, 4
    SBBO  r4, r1, P0_TC_EDGES, 4
    SBBO  r3, r1, P0_TC_TSCTR, 4
    SBBO  r6, r1, P0_TC_TMO, 4
    SBBO  r16, r1, P0_TC_GLITCH, 4
    ADD   r13, r13, 1
    SBBO  r13, r1, P0_TC_SEQ, 4
    QBA   wait_high

// CAP1 is read before the flag is cleared; returns through r12
pps:
    LBCO  r9, C3, ECAP_CAP1, 4
    LBCO  r15, C3, ECAP_TSCTR, 4
    LDI   r14, ECAP_CLR_CEVT1
    SBCO  r14.w0, C3, ECAP_ECCLR, 2
    ADD   r7, r7, 1
    SBBO  r7, r1, P0_PPS_SEQ, 4
    ADD   r8, r8, 1
    SBBO  r8, r1, P0_PPS_COUNT, 4
    SBBO  r9, r1, P0_PPS_CAP, 4
    SBBO  r15, r1, P0_PPS_DET, 4
    ADD   r7, r7, 1
    SBBO  r7, r1, P0_PPS_SEQ, 4
    JMP   r12.w0
