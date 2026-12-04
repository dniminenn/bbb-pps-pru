// SPDX-License-Identifier: MIT-0
#include "cmd.h"
#include "lib.h"
#include "reg.h"

/* " <number>" at p[i]: the index after it, or -1. An optional minus and one to six digits. */
static int take_int(const uint8_t* p, int n, int i, int32_t* v) {
  if (i >= n || p[i] != ' ') return -1;
  i++;
  int neg = i < n && p[i] == '-', d = 0;
  int32_t x = 0;
  if (neg) i++;
  for (; i < n && p[i] >= '0' && p[i] <= '9' && d < 7; i++, d++) x = x * 10 + (p[i] - '0');
  if (d < 1 || d > 6) return -1;
  *v = neg ? -x : x;
  return i;
}

/* t: the token's length */
static int cal_args(const uint8_t* p, int n, int t, int32_t* rx_ns, int32_t* tx_ns) {
  int i = take_int(p, n, t + 2, rx_ns);
  if (i < 0) return 0;
  return take_int(p, n, i, tx_ns) == n;
}

int cmd_cal(const uint8_t* p, int n, const char* token, int32_t* rx_ns, int32_t* tx_ns) {
  if (n > 0 && p[n - 1] == '\n') n--;
  int t = 0;
  while (token[t]) t++;
  return cal_args(p, n, t, rx_ns, tx_ns);
}

int cmd_parse(const uint8_t* p, int n, const char* token) {
  if (n > 0 && p[n - 1] == '\n') n--;
  if (n == 0) return CMD_STATS;
  int c = p[0];
  if (n == 1 && c == 'c') return CMD_CPTS;
  if (n == 1 && c == 'm') return CMD_SYNC;
  if (n == 1 && c == 'd') return CMD_DREQ;
  if (n == 1 && c == 'q') return CMD_PRU;
  if (n == 1 && c == 'p') return CMD_PPS;
  if (n == 1 && c == 'g') return CMD_TB;
  if (n == 1 && c == 'l') return CMD_LATCH;
  if (n == 1 && c == 't') return CMD_TXSTART;
  if (n == 1 && c == 'n') return CMD_NTP;
  if (n == 1 && c == 'e') return CMD_EXP_EVENTS;
  if (n == 1 && c == 'u') return CMD_EXP_PAIRS;
  if (n == 1 && c == 'b') return CMD_PRED;
  if (n == 1 && c == 'h') return CMD_HOLD;
  if (n == 1 && c == 'o') return CMD_PROBE;
  if (c != 'R' && c != 'W' && c != 'H' && c != 'S' && c != 'L' && c != 'C') return CMD_STATS;
  int t = 0;
  while (token[t]) t++;
  if (n < t + 2 || p[1] != ' ' || memcmp(p + 2, token, (size_t)t) != 0) return CMD_DENIED;
  if (c == 'C') {
    int32_t rx, tx;
    return cal_args(p, n, t, &rx, &tx) ? CMD_CAL : CMD_DENIED;
  }
  if (c == 'H') {
    /* a space and one to five digits, no more than a day */
    int d = n - (t + 3);
    if (d < 1 || d > 5 || p[t + 2] != ' ') return CMD_DENIED;
    for (int i = n - d; i < n; i++)
      if (p[i] < '0' || p[i] > '9') return CMD_DENIED;
    return cmd_seconds(p, n) <= 86400 ? CMD_PPS_IGNORE : CMD_DENIED;
  }
  if (n != t + 2) return CMD_DENIED;
  return c == 'R' ? CMD_RESET : c == 'S' ? CMD_STORE : c == 'L' ? CMD_LINUX : CMD_WDT_STOP;
}

uint32_t cmd_seconds(const uint8_t* p, int n) {
  if (n > 0 && p[n - 1] == '\n') n--;
  uint32_t v = 0;
  int i = n;
  while (i > 0 && p[i - 1] >= '0' && p[i - 1] <= '9') i--;
  for (; i < n; i++) v = v * 10 + (uint32_t)(p[i] - '0');
  return v;
}

const char* reset_reason(uint32_t r) {
  if (r & RSTST_WDT1) return "wdt1";
  if (r & RSTST_WARM_SW) return "warm_sw";
  if (r & RSTST_EXT_WARM) return "external_warm";
  if (r & RSTST_ICEPICK) return "icepick";
  if (r & RSTST_COLD) return "cold";
  return "none";
}

static void ob_kx(struct ob* o, const char* k, uint32_t v) {
  ob_s(o, k);
  ob_s(o, " 0x");
  ob_x(o, v);
  ob_s(o, "\n");
}

static void ob_hex2(struct ob* o, uint8_t v) {
  char b[3] = {"0123456789abcdef"[v >> 4], "0123456789abcdef"[v & 15], 0};
  ob_s(o, b);
}

int stats_text(char* buf, int max, const struct fw_stats* s, const char* version) {
  struct ob o = {buf, buf + max};
  ob_s(&o, "version ");
  ob_s(&o, version);
  ob_s(&o, "\n");
  ob_kv(&o, "up_s", s->up_s);
  ob_kv(&o, "link", s->link);
  ob_kv(&o, "speed_mbps", s->speed);
  ob_kv(&o, "full_duplex", s->full_duplex);
  ob_kv(&o, "link_changes", s->link_changes);
  ob_s(&o, "mac ");
  for (int i = 0; i < 6; i++) {
    if (i) ob_s(&o, ":");
    ob_hex2(&o, s->mac[i]);
  }
  ob_s(&o, "\n");
  ob_kv(&o, "mac_from_efuse", s->mac_from_efuse);
  ob_s(&o, "ip ");
  for (int i = 0; i < 4; i++) {
    if (i) ob_s(&o, ".");
    ob_d(&o, s->ip[i]);
  }
  ob_s(&o, "\n");
  ob_kv(&o, "phy_addr", s->phy_addr);
  ob_kx(&o, "phy_id", s->phy_id);
  ob_kv(&o, "rx_frames", s->rx_frames);
  ob_kv(&o, "rx_err", s->rx_err);
  ob_kv(&o, "rx_ours", s->rx_ours);
  ob_kv(&o, "tx_frames", s->tx_frames);
  ob_kv(&o, "tx_err", s->tx_err);
  ob_kv(&o, "arp", s->arp);
  ob_kv(&o, "icmp", s->icmp);
  ob_kv(&o, "udp", s->udp);
  ob_kv(&o, "cmds", s->cmds);
  ob_kv(&o, "denied", s->denied);
  ob_kv(&o, "hw_rx_good", s->hw_rxgood);
  ob_kv(&o, "hw_rx_crc", s->hw_rxcrc);
  ob_kv(&o, "hw_rx_align", s->hw_rxalign);
  ob_kv(&o, "hw_rx_sof_overrun", s->hw_rxsofov);
  ob_kv(&o, "hw_rx_mof_overrun", s->hw_rxmofov);
  ob_kv(&o, "hw_rx_dma_overrun", s->hw_rxdmaov);
  ob_kv(&o, "hw_tx_good", s->hw_txgood);
  ob_kv(&o, "hw_tx_underrun", s->hw_txunderrun);
  ob_kv(&o, "hw_tx_carrier", s->hw_txcarrier);
  ob_kx(&o, "mac_status", s->mac_status);
  ob_kx(&o, "dma_status", s->dma_status);
  ob_kv(&o, "cpsw_standby", s->stbyst);
  ob_kv(&o, "net_inits", s->net_inits);
  ob_kv(&o, "net_fails", s->net_fails);
  ob_kx(&o, "net_err", s->net_err);
  ob_kv(&o, "wdt_feeding", s->wdt_feeding);
  ob_kv(&o, "wdt_timeout_s", s->wdt_timeout_s);
  ob_s(&o, "reset_reason ");
  ob_s(&o, reset_reason(s->rstst));
  ob_s(&o, "\n");
  ob_kx(&o, "reset_rstst", s->rstst);
  ob_kx(&o, "prev_status", s->prev0);
  ob_kx(&o, "prev_detail", s->prev1);
  return (int)(o.p - buf);
}
