// SPDX-License-Identifier: MIT-0
// The statistics port: what a request asks for and the text of the answer.
#pragma once
#include <stdint.h>

enum { CMD_STATS, CMD_RESET, CMD_WDT_STOP, CMD_DENIED, CMD_CPTS, CMD_SYNC, CMD_DREQ, CMD_PRU, CMD_PPS,
       CMD_TB, CMD_LATCH, CMD_TXSTART, CMD_NTP, CMD_EXP_EVENTS, CMD_EXP_PAIRS, CMD_PRED, CMD_HOLD, CMD_PPS_IGNORE, CMD_STORE, CMD_LINUX, CMD_CAL, CMD_PROBE };

/* "s" (or anything unknown): statistics. "c": time stamp unit. "m", "d":
 * Sync and Delay_Req pairs against the grandmaster. "q": PRUs. "p": PPS captures.
 * "g": GPS and clock. "l", "t": timed-write latencies. "n": NTP server.
 * "e", "u": experiment events and transmit-start pairs. "b": how far basic
 * replies left from when they said. "h": holdover. "o": other servers as
 * measured from here.
 * "H <token> <seconds>": act as if GPS pulses stop for that long, 0 to end; the
 * seconds are in *arg when it is given. "S <token>": save the learned
 * TCXO table now. "R <token>": warm reset. "L <token>": warm reset into Linux.
 * "W <token>": stop feeding the watchdog. "C <token> <rx_ns> <tx_ns>": set the
 * calibration until the next reset. One trailing newline is ignored.
 * A state-changing letter with any other token is CMD_DENIED. */
int cmd_parse(const uint8_t* p, int n, const char* token);
/* The two numbers of an accepted "C". 0 if it is not well formed. */
int cmd_cal(const uint8_t* p, int n, const char* token, int32_t* rx_ns, int32_t* tx_ns);
/* The seconds of an accepted "H"; at most a day. */
uint32_t cmd_seconds(const uint8_t* p, int n);

/* The most specific source in PRM_RSTST (8.1.13.5.3). */
const char* reset_reason(uint32_t rstst);

struct fw_stats {
  uint32_t up_s;
  uint32_t link, speed, full_duplex;
  uint32_t phy_addr, phy_id;
  uint8_t mac[6], ip[4];
  uint32_t mac_from_efuse;
  uint32_t rx_frames, rx_err, rx_ours, tx_frames, tx_err;
  uint32_t arp, icmp, udp, cmds, denied;
  uint32_t net_inits, net_fails, net_err, link_changes;
  uint32_t wdt_feeding, wdt_timeout_s;
  uint32_t rstst, prev0, prev1;
  /* CPSW statistics block, port 1 and host port together */
  uint32_t hw_rxgood, hw_rxcrc, hw_rxalign, hw_rxsofov, hw_rxmofov, hw_rxdmaov;
  uint32_t hw_txgood, hw_txunderrun, hw_txcarrier;
  uint32_t mac_status, dma_status, stbyst;
};

int stats_text(char* buf, int max, const struct fw_stats* s, const char* version);
