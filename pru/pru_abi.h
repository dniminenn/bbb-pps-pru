// SPDX-License-Identifier: MIT-0
// Shared-memory layout and constants of the two PRU programs. Included by the
// PRU assembler (pasm) and by C: plain #defines with integer values only.
#ifndef PRU_ABI_H
#define PRU_ABI_H

#define PRU_ABI_VERSION 1

// PRU0: PPS capture and DS3231 32 kHz edges. Its data RAM 0 (ARM 0x4A300000).
#define P0_MAGIC 0x00        // P0_MAGIC_VAL once the eCAP is set up
#define P0_ABI 0x04
#define P0_ALIVE 0x08        // counts while PRU0 is outside the armed 32 kHz wait
#define P0_PPS_SEQ 0x10      // odd while the four words below are being written
#define P0_PPS_COUNT 0x14    // pulses captured since PRU0 started
#define P0_PPS_CAP 0x18      // eCAP CAP1: TSCTR latched in silicon at the rising edge
#define P0_PPS_DET 0x1C      // TSCTR when PRU0 took CAP1 out (diagnostic)
#define P0_TC_SEQ 0x20       // odd while the four words below are being written
#define P0_TC_EDGES 0x24     // falling edges counted, a multiple of P0_SNAP_EDGES
#define P0_TC_TSCTR 0x28     // TSCTR read on detecting that edge
#define P0_TC_TMO 0x2C       // armed waits that timed out (32 kHz stopped high)
#define P0_TC_GLITCH 0x30    // rises rejected: pin low again after the blanking
#define P0_SIZE 0x40
#define P0_MAGIC_VAL 0x30555250  // "PRU0"

#define P0_SNAP_EDGES 256    // power of two, at most 65536: a snapshot every N falling edges
#define P0_BLANK_ITERS 64    // after a rise, ~10-cycle loops (about 3 us) before a fall may count
#define P0_ARM_ITERS 8192    // 3-cycle polls (123 us) before the armed wait gives up

// PRU1: command mailbox. Its data RAM 1 (ARM 0x4A302000).
#define P1_MAGIC 0x00        // P1_MAGIC_VAL once the mailbox is served
#define P1_ABI 0x04
#define P1_ALIVE 0x08        // counts in the idle loop and while a fire waits
#define P1_OCP_OK 0x0C       // 1: SYSCFG SUB_MWAIT cleared after STANDBY_INIT was dropped
#define P1_REQ 0x10          // ARM: written last, to ACK + 1
#define P1_OP 0x14           // ARM: P1_OP_*
#define P1_ARG0 0x18         // fire: TSCTR target
#define P1_ARG1 0x1C         // fire: address of the 32-bit write
#define P1_ARG2 0x20         // fire: value written
#define P1_ARG3 0x24         // fire: P1_FL_*
#define P1_ABORT 0x28        // ARM: the REQ value of a fire to give up
#define P1_ACK 0x30          // PRU1: written last, equal to REQ when done
#define P1_STATUS 0x34       // PRU1: P1_ST_*
#define P1_RES0 0x38         // fire: TSCTR read the wait was timed from; bridge: t1
#define P1_RES1 0x3C         // fire: TSCTR read after the write;          bridge: t2 after TS_PUSH
#define P1_RES2 0x40         // fire: TSCTR after the read-back;            bridge: t3 after reading CPTS
#define P1_RES3 0x44         // fire: value read back;                      bridge: CPTS_CONTROL
#define P1_SIZE 0x48
#define P1_MAGIC_VAL 0x31555250  // "PRU1"

#define P1_OP_PING 1
#define P1_OP_FIRE 2
#define P1_OP_BRIDGE 3

#define P1_ST_OK 1
#define P1_ST_MISSED 2       // the target was past, or nearer than P1_FIRE_LEAD
#define P1_ST_BADOP 3
#define P1_ST_ABORTED 4

#define P1_FL_READBACK_BIT 0 // fire: read the address back after the write

#define P1_FIRE_COARSE 64    // the coarse wait ends at most this many ticks before the target
#define P1_FIRE_LEAD 8       // cycles from the timing read to the write, besides the delay
#define P1_MWAIT_ITERS 4096

// ICSS eCAP (TRM 15.3.4.1), PRU constant table entry C3
#define ECAP_TSCTR 0x00
#define ECAP_CAP1 0x08
#define ECAP_ECCTL1 0x28
#define ECAP_ECCTL2 0x2A
#define ECAP_ECFLG 0x2E
#define ECAP_ECCLR 0x30
#define ECAP_ECCTL1_VAL 0x8100  // FREE_SOFT=2 run free, CAPLDEN, CAP1 rising, absolute
#define ECAP_ECCTL2_VAL 0x0010  // capture mode, TSCTR runs, continuous, wrap after CEVT1
#define ECAP_CEVT1_BIT 1
#define ECAP_CLR_CEVT1 0x0003   // CEVT1 and INT

// ICSS CFG (TRM 4.5.9), PRU constant table entry C4
#define CFG_SYSCFG 0x04
#define SYSCFG_STANDBY_INIT_BIT 4
#define SYSCFG_SUB_MWAIT_BIT 5

// CPSW CPTS (TRM 14.5.3)
#define CPTS_BASE 0x4A100C00
#define CPTS_CONTROL 0x04
#define CPTS_TS_PUSH 0x0C

#endif
