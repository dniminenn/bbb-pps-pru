// SPDX-License-Identifier: MIT-0
// AM335x registers the PRU loader touches, from the TRM (SPRUH73Q). Names are
// prefixed so this header can sit beside fw/reg.h.
#pragma once
#include <stdint.h>

#define PRU_REG(a) (*(volatile uint32_t*)(a))

/* PRCM: CM_PER 8.1.12.1 (0x44E00000), CM_DPLL 8.1.12.3 (0x44E00500), PRM_PER 8.1.13.2 (0x44E00C00) */
#define PRU_CM_PER_ICSS_CLKCTRL PRU_REG(0x44E000E8u)   /* 8.1.12.1.41 */
#define PRU_CM_PER_ICSS_CLKSTCTRL PRU_REG(0x44E00140u) /* 8.1.12.1.54 */
#define PRU_CLKSEL_ICSS_OCP_CLK PRU_REG(0x44E00530u)   /* 8.1.12.3.11: 0 = L3F (CORE_CLKOUTM4, 200 MHz) */
#define PRU_RM_PER_RSTCTRL PRU_REG(0x44E00C00u)        /* 8.1.13.2.1 */
#define PRU_ICSS_LRST (1u << 1)
#define PRU_MODULEMODE_ENABLE 2u
#define PRU_IDLEST(v) (((v) >> 16) & 3u)
#define PRU_CLKTRCTRL_SW_WKUP 2u

/* Control module pads, 9.3.1.50 (offsets 9-10) */
#define PRU_CTRL_CONF(off) PRU_REG(0x44E10000u + (off))
#define PRU_CONF_GPMC_AD15 0x83Cu        /* P8_15 */
#define PRU_CONF_XDMA_EVENT_INTR1 0x9B4u /* P9_41A */
#define PRU_CONF_MCASP0_AXR1 0x9A8u      /* P9_41B */
#define PRU_PAD_RXACTIVE (1u << 5)
#define PRU_PAD_PULLUP (1u << 4)
#define PRU_PAD_PULL_OFF (1u << 3)

/* PRU-ICSS global map, 4.3.2 (base from the L4 fast map, 2.1) */
#define PRU_ICSS 0x4A300000u
#define PRU_ICSS_DRAM0 (PRU_ICSS + 0x00000u)
#define PRU_ICSS_DRAM1 (PRU_ICSS + 0x02000u)
#define PRU_ICSS_PRU0_CTRL (PRU_ICSS + 0x22000u)
#define PRU_ICSS_PRU1_CTRL (PRU_ICSS + 0x24000u)
#define PRU_ICSS_CFG (PRU_ICSS + 0x26000u)
#define PRU_ICSS_ECAP (PRU_ICSS + 0x30000u)
#define PRU_ICSS_IRAM0 (PRU_ICSS + 0x34000u)
#define PRU_ICSS_IRAM1 (PRU_ICSS + 0x38000u)
#define PRU_DRAM_SIZE 0x2000u
#define PRU_IRAM_SIZE 0x2000u

/* PRU_CTRL, 4.5.1.1 */
#define PRU_CTL_CTRL 0x00u
#define PRU_CTL_STS 0x04u
#define PRU_CTL_CYCLE 0x0Cu
#define PRU_CTRL_SOFT_RST_N (1u << 0)
#define PRU_CTRL_EN (1u << 1)
#define PRU_CTRL_CTR_EN (1u << 3)
#define PRU_CTRL_RUNSTATE (1u << 15)

/* CFG SYSCFG, 4.5.9.2 */
#define PRU_CFG_SYSCFG PRU_REG(PRU_ICSS_CFG + 0x04u)
#define PRU_SYSCFG_STANDBY_INIT (1u << 4)
#define PRU_SYSCFG_SUB_MWAIT (1u << 5)

/* eCAP TSCTR, 15.3.4.1.1 */
#define PRU_ECAP_TSCTR PRU_REG(PRU_ICSS_ECAP + 0x00u)

/* CPSW addresses the ARM hands to fire/bridge: STATERAM 14.5.5.1, CPTS 14.5.3 */
#define PRU_CPDMA_TX0_HDP 0x4A100A00u
#define PRU_CPTS_EVENT_POP 0x4A100C30u
#define PRU_CPTS_EVENT_LOW 0x4A100C34u
#define PRU_CPTS_EVENT_HIGH 0x4A100C38u
#define PRU_CPTS_EVENT_TYPE(high) (((high) >> 20) & 15u) /* 0: push */
