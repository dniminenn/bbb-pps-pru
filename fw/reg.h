// SPDX-License-Identifier: MIT-0
// AM335x registers used by the firmware. Addresses and fields are from the
// TRM (SPRUH73Q); the section is given for each block.
#pragma once
#include <stdint.h>

#define REG(a) (*(volatile uint32_t*)(a))
#define BIT(n) (1u << (n))

/* --- PRCM (8.1.12, 8.1.13) ----------------------------------------------- */
#define CM_PER 0x44E00000u
#define CM_WKUP 0x44E00400u
#define CM_DPLL 0x44E00500u
#define CM_RTC 0x44E00800u
#define PRM_DEV 0x44E00F00u

#define CM_PER_L4LS_CLKSTCTRL REG(CM_PER + 0x000)
#define CM_PER_CPGMAC0_CLKCTRL REG(CM_PER + 0x014)
#define CM_PER_OCMCRAM_CLKCTRL REG(CM_PER + 0x02C)
#define CM_PER_L4LS_CLKCTRL REG(CM_PER + 0x060)
#define CM_PER_TIMER2_CLKCTRL REG(CM_PER + 0x080)
#define CM_PER_L4HS_CLKSTCTRL REG(CM_PER + 0x11C)
#define CM_PER_L4HS_CLKCTRL REG(CM_PER + 0x120)
#define CM_PER_CPSW_CLKSTCTRL REG(CM_PER + 0x144)
#define CM_WKUP_CONTROL_CLKCTRL REG(CM_WKUP + 0x004)
#define CM_WKUP_WDT1_CLKCTRL REG(CM_WKUP + 0x0D4)
#define CLKSEL_TIMER2_CLK REG(CM_DPLL + 0x008)
#define CLKSEL_WDT1_CLK REG(CM_DPLL + 0x038)
#define CM_RTC_RTC_CLKCTRL REG(CM_RTC + 0x000)
#define CM_RTC_CLKSTCTRL REG(CM_RTC + 0x004)

#define MODULEMODE_ENABLE 2u
#define IDLEST(v) (((v) >> 16) & 3u) /* 0: functional */
#define STBYST BIT(18)
#define CLKTRCTRL_SW_WKUP 2u

#define PRM_RSTCTRL REG(PRM_DEV + 0x00)
#define PRM_RSTST REG(PRM_DEV + 0x08)
#define RST_GLOBAL_WARM_SW BIT(0)
#define RSTST_COLD BIT(0)
#define RSTST_WARM_SW BIT(1)
#define RSTST_WDT1 BIT(4)
#define RSTST_EXT_WARM BIT(5)
#define RSTST_ICEPICK BIT(9)

/* --- Control module (9.3.1) ---------------------------------------------- */
#define CTRL 0x44E10000u
#define CTRL_STATUS REG(CTRL + 0x040)
#define CTRL_MAC_ID0_LO REG(CTRL + 0x630)
#define CTRL_MAC_ID0_HI REG(CTRL + 0x634)
#define CTRL_GMII_SEL REG(CTRL + 0x650)
#define CTRL_CONF(off) REG(CTRL + (off))
/* conf_<module>_<pin> (9.3.1.50) */
#define PAD_RXACTIVE BIT(5)
#define PAD_PULLUP BIT(4)
#define PAD_PULL_OFF BIT(3)
#define CONF_MII1_RX_ER 0x910u
#define CONF_MII1_TX_EN 0x914u
#define CONF_MII1_RX_DV 0x918u
#define CONF_MII1_TXD3 0x91Cu
#define CONF_MII1_TXD2 0x920u
#define CONF_MII1_TXD1 0x924u
#define CONF_MII1_TXD0 0x928u
#define CONF_MII1_TX_CLK 0x92Cu
#define CONF_MII1_RX_CLK 0x930u
#define CONF_MII1_RXD3 0x934u
#define CONF_MII1_RXD2 0x938u
#define CONF_MII1_RXD1 0x93Cu
#define CONF_MII1_RXD0 0x940u
#define CONF_MDIO 0x948u
#define CONF_MDC 0x94Cu

/* --- WDT1 (20.4.4) -------------------------------------------------------- */
#define WDT1 0x44E35000u
#define WDT_WDSC REG(WDT1 + 0x10)
#define WDT_WCLR REG(WDT1 + 0x24)
#define WDT_WCRR REG(WDT1 + 0x28)
#define WDT_WLDR REG(WDT1 + 0x2C)
#define WDT_WTGR REG(WDT1 + 0x30)
#define WDT_WWPS REG(WDT1 + 0x34)
#define WDT_WSPR REG(WDT1 + 0x48)
#define WDT_WIRQENCLR REG(WDT1 + 0x60)
#define WCLR_PRE BIT(5)
#define WWPS_WCLR BIT(0)
#define WWPS_WCRR BIT(1)
#define WWPS_WLDR BIT(2)
#define WWPS_WTGR BIT(3)
#define WWPS_WSPR BIT(4)

/* --- RTC_SS (20.3.5) ------------------------------------------------------ */
#define RTC 0x44E3E000u
#define RTC_SCRATCH0 REG(RTC + 0x60)
#define RTC_SCRATCH1 REG(RTC + 0x64)
#define RTC_SCRATCH2 REG(RTC + 0x68)
#define RTC_KICK0R REG(RTC + 0x6C)
#define RTC_KICK1R REG(RTC + 0x70)
#define RTC_KICK0_KEY 0x83E70B13u
#define RTC_KICK1_KEY 0x95A4F1E0u

/* --- DMTIMER2 (20.1.5) ---------------------------------------------------- */
#define TIMER2 0x48040000u
#define TMR_TIOCP_CFG REG(TIMER2 + 0x10)
#define TMR_IRQENABLE_CLR REG(TIMER2 + 0x30)
#define TMR_TCLR REG(TIMER2 + 0x38)
#define TMR_TCRR REG(TIMER2 + 0x3C)
#define TMR_TLDR REG(TIMER2 + 0x40)
#define TMR_TWPS REG(TIMER2 + 0x48)
#define TMR_TSICR REG(TIMER2 + 0x54)
#define TCLR_ST BIT(0)
#define TCLR_AR BIT(1)
#define TIOCP_SOFTRESET BIT(0)

/* --- CPSW (14.5; memory map 2.1) ------------------------------------------ */
#define CPSW_SS 0x4A100000u
#define CPSW_PORT 0x4A100100u
#define CPSW_CPDMA 0x4A100800u
#define CPSW_STATS 0x4A100900u
#define CPSW_STATERAM 0x4A100A00u
#define CPSW_CPTS 0x4A100C00u
#define CPSW_ALE 0x4A100D00u
#define CPSW_SL1 0x4A100D80u
#define CPSW_SL2 0x4A100DC0u
#define CPSW_MDIO 0x4A101000u
#define CPSW_WR 0x4A101200u
#define CPPI_RAM 0x4A102000u
#define CPPI_RAM_SIZE 0x2000u

/* CPSW_SS (14.5.8) */
#define SS_CONTROL REG(CPSW_SS + 0x04)
#define SS_SOFT_RESET REG(CPSW_SS + 0x08)
#define SS_STAT_PORT_EN REG(CPSW_SS + 0x0C)

/* CPSW_PORT (14.5.6) */
#define P1_SA_LO REG(CPSW_PORT + 0x120)
#define P1_SA_HI REG(CPSW_PORT + 0x124)

/* CPDMA (14.5.2) */
#define DMA_TX_CONTROL REG(CPSW_CPDMA + 0x04)
#define DMA_TX_TEARDOWN REG(CPSW_CPDMA + 0x08)
#define DMA_RX_CONTROL REG(CPSW_CPDMA + 0x14)
#define DMA_RX_TEARDOWN REG(CPSW_CPDMA + 0x18)
#define DMA_SOFT_RESET REG(CPSW_CPDMA + 0x1C)
#define DMA_CONTROL REG(CPSW_CPDMA + 0x20)
#define DMA_STATUS REG(CPSW_CPDMA + 0x24)
#define DMA_RX_BUFFER_OFFSET REG(CPSW_CPDMA + 0x28)
#define DMA_TX_INTMASK_CLEAR REG(CPSW_CPDMA + 0x8C)
#define DMA_RX_INTMASK_CLEAR REG(CPSW_CPDMA + 0xAC)
#define DMA_DMA_INTMASK_CLEAR REG(CPSW_CPDMA + 0xBC)

/* CPDMA_STATERAM (14.5.5) */
#define TX_HDP(ch) REG(CPSW_STATERAM + 0x00 + 4 * (ch))
#define RX_HDP(ch) REG(CPSW_STATERAM + 0x20 + 4 * (ch))
#define TX_CP(ch) REG(CPSW_STATERAM + 0x40 + 4 * (ch))
#define RX_CP(ch) REG(CPSW_STATERAM + 0x60 + 4 * (ch))
#define CP_TEARDOWN 0xFFFFFFFCu

/* CPSW_STATS (14.3.2.20) */
#define ST_RXGOOD REG(CPSW_STATS + 0x00)
#define ST_RXCRC REG(CPSW_STATS + 0x10)
#define ST_RXALIGN REG(CPSW_STATS + 0x14)
#define ST_RXOVERSIZE REG(CPSW_STATS + 0x18)
#define ST_RXUNDERSIZE REG(CPSW_STATS + 0x20)
#define ST_TXGOOD REG(CPSW_STATS + 0x34)
#define ST_TXCOLL REG(CPSW_STATS + 0x48)
#define ST_TXUNDERRUN REG(CPSW_STATS + 0x5C)
#define ST_TXCARRIER REG(CPSW_STATS + 0x60)
#define ST_RXSOFOVERRUN REG(CPSW_STATS + 0x84)
#define ST_RXMOFOVERRUN REG(CPSW_STATS + 0x88)
#define ST_RXDMAOVERRUN REG(CPSW_STATS + 0x8C)

/* ALE (14.5.1) */
#define ALE_CONTROL REG(CPSW_ALE + 0x08)
#define ALE_TBLCTL REG(CPSW_ALE + 0x20)
#define ALE_TBLW2 REG(CPSW_ALE + 0x34)
#define ALE_TBLW1 REG(CPSW_ALE + 0x38)
#define ALE_TBLW0 REG(CPSW_ALE + 0x3C)
#define ALE_PORTCTL(p) REG(CPSW_ALE + 0x40 + 4 * (p))
#define ALE_ENABLE BIT(31)
#define ALE_CLEAR_TABLE BIT(30)
#define ALE_BYPASS BIT(4)
#define ALE_TBL_WRITE BIT(31)
#define ALE_PORT_FORWARD 3u
#define ALE_NO_LEARN BIT(4)
#define ALE_ENTRIES 1024

/* CPGMAC_SL (14.5.7) */
#define SL_MACCONTROL(b) REG((b) + 0x04)
#define SL_MACSTATUS(b) REG((b) + 0x08)
#define SL_SOFT_RESET(b) REG((b) + 0x0C)
#define SL_RX_MAXLEN(b) REG((b) + 0x10)
#define MAC_FULLDUPLEX BIT(0)
#define MAC_GMII_EN BIT(5)

/* MDIO (14.5.10) */
#define MDIO_CONTROL REG(CPSW_MDIO + 0x04)
#define MDIO_ALIVE REG(CPSW_MDIO + 0x08)
#define MDIO_LINK REG(CPSW_MDIO + 0x0C)
#define MDIO_USERACCESS0 REG(CPSW_MDIO + 0x80)
#define MDIO_ENABLE BIT(30)
#define MDIO_GO BIT(31)
#define MDIO_WRITE BIT(30)
#define MDIO_ACK BIT(29)

/* CPSW_WR (14.5.9) */
#define WR_SOFT_RESET REG(CPSW_WR + 0x04)
#define WR_CONTROL REG(CPSW_WR + 0x08)
#define WR_C0_RX_THRESH_EN REG(CPSW_WR + 0x10)
#define WR_C0_RX_EN REG(CPSW_WR + 0x14)
#define WR_C0_TX_EN REG(CPSW_WR + 0x18)
#define WR_C0_MISC_EN REG(CPSW_WR + 0x1C)

/* CPPI buffer descriptor word 3 (14.3.2.4.1) */
#define BD_SOP BIT(31)
#define BD_EOP BIT(30)
#define BD_OWNER BIT(29)
#define BD_EOQ BIT(28)
#define BD_TDOWN BIT(27)
#define BD_PASS_CRC BIT(26)
#define BD_TO_PORT_EN BIT(20)
#define BD_TO_PORT(p) ((uint32_t)(p) << 16)
#define BD_RX_ERRS (BIT(25) | BIT(24) | BIT(22) | (3u << 20)) /* long, short, overrun, pkt_err */
#define BD_LEN_MASK 0x7FFu
