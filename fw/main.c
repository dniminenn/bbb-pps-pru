// SPDX-License-Identifier: MIT-0
// One loop, no interrupts. Brings up Ethernet, answers ARP, ping and the
// statistics port, and goes back to Linux (warm reset) when anything is wrong.
#include "cmd.h"
#include "config.h"
#include "cpsw.h"
#include "clock.h"
#include "cpts.h"
#include "div.h"
#include "estore.h"
#include "eth.h"
#include "exp.h"
#include "hw.h"
#include "lib.h"
#include "meas.h"
#include "ntp.h"
#include "ntpc.h"
#include "proto.h"
#include "ptp.h"
#include "prut.h"
#include "ptpm.h"
#include "status.h"
#include "tb.h"
#include "txg.h"

#ifndef VERSION
#define VERSION "dev"
#endif

static uint8_t mac[6];
/* room in front of the frame for a VLAN tag */
static uint8_t txraw[VLAN_TAG + CPSW_BUF] __attribute__((aligned(64)));
static uint8_t* const txb = txraw + VLAN_TAG;
static uint8_t rxv[CPSW_BUF];
static char text[1472];

static struct fw_stats st;
static struct link link;
static int net_ok, net_tries, wdt_feeding, tx_fail_run, reset_pending, link_seen;
static uint32_t last_rx_s, last_peer_s, announce, reset_at;
static uint32_t cpts_last, cpts_per_s, cpts_now_fail, rx_stamp_want, rx_stamp_got;
static int cpts_have_last;
static struct {
  uint32_t req, bad, unlocked, basic, il, timed, late, unstamped, unsent, div_ok;
  uint32_t primed, unprimed;
} ns;
/* An address of this board: untagged, or on the VLAN. */
struct nif {
  uint8_t ip[4];
  int vid;        /* -1: untagged */
  struct txg txg; /* for a frame the length of an NTP reply */
};
static struct nif lan = {CFG_IP, -1, {0}}, vlan = {CFG_VLAN_IP, CFG_VLAN, {0}};
/* The one the frame in txb leaves on: the LAN except while a VLAN frame is handled. */
static struct nif* nif = &lan;
static uint32_t vlan_rx;
static int32_t cal_rx_ns, cal_tx_ns;

static void cal_set(int32_t rx_ns, int32_t tx_ns) {
  cal_rx_ns = rx_ns;
  cal_tx_ns = tx_ns;
}
static struct ptp_port ptp;
static struct { uint32_t sync, follow_up, announce, delay_req, delay_resp, unmeas, untimed; } pst;
#define NTP_FRAME_PAYLOAD 48
#define PRED_LOG 64
static struct { uint32_t n; int16_t v[PRED_LOG]; uint16_t rx_us[PRED_LOG]; } pred_log;

static int pred_text(char* buf, int max) {
  struct ob o = {buf, buf + max};
  uint32_t have = pred_log.n < PRED_LOG ? pred_log.n : PRED_LOG;
  for (uint32_t i = pred_log.n - have; i != pred_log.n; i++) {
    ob_d(&o, i); ob_s(&o, " ");
    ob_d(&o, pred_log.v[i % PRED_LOG]); ob_s(&o, " ");
    ob_d(&o, pred_log.rx_us[i % PRED_LOG]); ob_s(&o, "\n");
  }
  return (int)(o.p - buf);
}

/* The frame built at txb as it goes on the wire. Once for each frame built. */
static const uint8_t* wire(int* len) {
  if (nif->vid < 0) return txb;
  *len += VLAN_TAG;
  return vlan_push(txb, nif->vid);
}

static int send_at(int len, uint32_t target, uint32_t* ts, int* stamped) {
  const uint8_t* f = wire(&len);
  return prut_send(f, len, target, ts, stamped);
}

static int send_soon(int len, uint32_t* target, uint32_t* ts, int* stamped) {
  const uint8_t* f = wire(&len);
  return prut_send_soon(f, len, target, ts, stamped);
}

static int send(int len) {
  if (!net_ok || !link.up) return 0;
  /* so the only transmit event afterwards is this frame's */
  cpts_tx_flush();
  const uint8_t* f = wire(&len);
  if (cpsw_tx(f, len) == 0) {
    st.tx_frames++;
    tx_fail_run = 0;
    return 1;
  }
  st.tx_err++;
  /* the transmit side is stuck: start Ethernet again from reset */
  if (++tx_fail_run >= 8) net_ok = 0;
  return 0;
}

static int cpts_text(char* buf, int max) {
  const struct cpts_stats* c = cpts_get_stats();
  const struct tsq* q = cpts_rx_queue();
  const struct meas_stats* m = meas_get_stats();
  struct ob o = {buf, buf + max};
  ob_kv(&o, "up_s", st.up_s);
  ob_kv(&o, "cpts_per_s", cpts_per_s);
  ob_kv(&o, "cpts_now_fail", cpts_now_fail);
  ob_kv(&o, "events", c->events);
  ob_kv(&o, "rx_events", c->rx_events);
  ob_kv(&o, "tx_events", c->tx_events);
  ob_kv(&o, "pushes", c->pushes);
  ob_kv(&o, "rollovers", c->rollovers);
  ob_kv(&o, "other", c->other);
  ob_kv(&o, "max_drain", c->max_drain);
  ob_kv(&o, "full_drains", c->full_drains);
  ob_kv(&o, "tx_missed", c->tx_missed);
  ob_kv(&o, "rx_frames", st.rx_frames);
  ob_kv(&o, "rx_stamp_want", rx_stamp_want);
  ob_kv(&o, "rx_stamp_got", rx_stamp_got);
  ob_kv(&o, "rxq_in_order", q->in_order);
  ob_kv(&o, "rxq_resynced", q->resynced);
  ob_kv(&o, "rxq_missed", q->missed);
  ob_kv(&o, "rxq_pass_miss", q->pass_miss);
  ob_kv(&o, "rxq_dropped", q->dropped);
  ob_kv(&o, "rxq_len", tsq_len(q));
  ob_kv(&o, "syncs", m->syncs);
  ob_kv(&o, "sync_unstamped", m->sync_unstamped);
  ob_kv(&o, "follow_ups", m->follow_ups);
  ob_kv(&o, "sync_pairs", m->sync_pairs);
  ob_kv(&o, "dreq_sent", m->dreq_sent);
  ob_kv(&o, "dreq_unstamped", m->dreq_unstamped);
  ob_kv(&o, "dresp", m->dresp);
  ob_kv(&o, "dreq_pairs", m->dreq_pairs);
  uint32_t r[5];
  cpts_regs(r);
  ob_s(&o, "regs");
  for (int i = 0; i < 5; i++) { ob_s(&o, " "); ob_x(&o, r[i]); }
  ob_s(&o, " ");
  ob_x(&o, ALE_CONTROL);
  ob_s(&o, "\n");
  return (int)(o.p - buf);
}

static void snapshot(void) {
  st.link = (uint32_t)link.up;
  st.speed = (uint32_t)link.speed;
  st.full_duplex = (uint32_t)link.full;
  st.phy_addr = (uint32_t)cpsw_phy_addr();
  st.phy_id = cpsw_phy_id();
  st.wdt_feeding = (uint32_t)wdt_feeding;
  st.hw_rxgood = ST_RXGOOD;
  st.hw_rxcrc = ST_RXCRC;
  st.hw_rxalign = ST_RXALIGN;
  st.hw_rxsofov = ST_RXSOFOVERRUN;
  st.hw_rxmofov = ST_RXMOFOVERRUN;
  st.hw_rxdmaov = ST_RXDMAOVERRUN;
  st.hw_txgood = ST_TXGOOD;
  st.hw_txunderrun = ST_TXUNDERRUN;
  st.hw_txcarrier = ST_TXCARRIER;
  st.mac_status = SL_MACSTATUS(CPSW_SL1);
  st.dma_status = DMA_STATUS;
  st.stbyst = (CM_PER_CPGMAC0_CLKCTRL & STBYST) != 0;
}

static int ntp_text(char* buf, int max) {
  struct ob o = {buf, buf + max};
  ob_kv(&o, "ntp_requests", ns.req);
  ob_kv(&o, "ntp_bad", ns.bad);
  ob_kv(&o, "ntp_unlocked", ns.unlocked);
  ob_kv(&o, "ntp_basic", ns.basic);
  ob_kv(&o, "ntp_interleaved", ns.il);
  ob_kv(&o, "ntp_timed", ns.timed);
  ob_kv(&o, "ntp_late", ns.late);
  ob_kv(&o, "ntp_unstamped", ns.unstamped);
  ob_kv(&o, "ntp_unsent", ns.unsent);
  ob_kv(&o, "div_selftest", ns.div_ok);
  ob_kv(&o, "ptp_domain", CFG_PTP_DOMAIN);
  ob_kv(&o, "ptp_sync", pst.sync);
  ob_kv(&o, "ptp_follow_up", pst.follow_up);
  ob_kv(&o, "ptp_unmeasured", pst.unmeas);
  ob_kv(&o, "ptp_announce", pst.announce);
  ob_kv(&o, "ptp_delay_req", pst.delay_req);
  ob_kv(&o, "ptp_delay_resp", pst.delay_resp);
  ob_kv(&o, "ptp_untimed", pst.untimed);
  ob_kv(&o, "tx_onchip", cpsw_tx_onchip());
  ob_kv(&o, "ntp_primed", ns.primed);
  ob_kv(&o, "ntp_unprimed", ns.unprimed);
  ob_kv(&o, "txg_lmin", lan.txg.lmin);
  ob_kv(&o, "txg_samples", lan.txg.samples);
  ob_kv(&o, "txg_rate_q8", lan.txg.rate_q8);
  ob_kv(&o, "txg_planned", lan.txg.planned);
  ob_kv(&o, "txg_on_slot", lan.txg.on_slot);
  ob_kv(&o, "txg_off_slot", lan.txg.off_slot);
  ob_kv(&o, "txg_last_err", lan.txg.last_err);
  ob_kv(&o, "cal_rx_ns", cal_rx_ns);
  ob_kv(&o, "cal_tx_ns", cal_tx_ns);
  if (CFG_VLAN >= 0) {
    ob_kv(&o, "vlan_rx", vlan_rx);
    ob_kv(&o, "vlan_txg_lmin", vlan.txg.lmin);
    ob_kv(&o, "vlan_txg_samples", vlan.txg.samples);
    ob_kv(&o, "vlan_txg_on_slot", vlan.txg.on_slot);
    ob_kv(&o, "vlan_txg_off_slot", vlan.txg.off_slot);
  }
  return (int)(o.p - buf);
}

static int clock_of_cpts(uint32_t c, uint32_t* s, uint32_t* f) { return tb_ntp_cpts(c, 0, s, f); }

/* --- PTP grandmaster: two-step Sync, Announce, Delay_Resp ----------------- */

/* A frame for the PTP group: one hop, like every PTP implementation sends it. */
static int ptp_group_frame(const uint8_t* msg, int n, uint16_t port) {
  int len = build_udp(txb, mac, nif->ip, ptp_group_mac, ptp_group_ip, port, port, msg, n);
  ip_set_ttl(txb, 1);
  udp_finish(txb);
  return len;
}

/* Once a second: a Sync, the Follow_Up with the time it left, and every other
 * second an Announce. Nothing is sent while the clock is not locked. */
static void ptp_second(void) {
  static uint16_t seq_sync, seq_announce;
  uint8_t msg[PTP_ANNOUNCE_LEN];
  if (CFG_PTP_DOMAIN < 0 || !net_ok || !link.up || !tb_locked()) return;
  if (st.up_s % 2 == 0) {
    struct ptp_quality q = {6, 0x21, 0x20, 1, PTP_UTC_OFFSET};
    if (tb_holdover()) {
      q.clock_class = 7;
      q.accuracy = ptp_accuracy(tb_grow_ns() + 100);
      q.time_source = 0xA0;
    }
    int n = ptp_announce(msg, &ptp, seq_announce++, &q);
    if (!send(ptp_group_frame(msg, n, PTP_GENERAL_PORT))) return;
    pst.announce++;
  }
  uint16_t seq = seq_sync++;
  int n = ptp_sync(msg, &ptp, seq);
  uint32_t tx_ts, s, f;
  int stamped;
  uint32_t at;
  if (!send_soon(ptp_group_frame(msg, n, PTP_EVENT_PORT), &at, &tx_ts, &stamped)) {
    st.tx_err++;
    return;
  }
  st.tx_frames++;
  pst.sync++;
  /* a Sync whose departure was not measured gets no Follow_Up: the client drops it */
  if (!stamped || !tb_ntp_cpts(tx_ts, cal_tx_ns, &s, &f)) { pst.unmeas++; return; }
  struct ptp_time t;
  ptp_from_ntp(s, f, PTP_UTC_OFFSET, &t);
  n = ptp_follow_up(msg, &ptp, seq, &t);
  if (send(ptp_group_frame(msg, n, PTP_GENERAL_PORT))) pst.follow_up++;
}

/* A Delay_Req, sent to the group or to this address alone: answered to the
 * group with the time its first bit arrived. */
static void ptp_delay(const struct udp_in* u, int stamped, uint32_t rx_ts) {
  uint8_t msg[PTP_DELAY_RESP_LEN];
  uint32_t s, f;
  if (CFG_PTP_DOMAIN < 0 || !ptp_delay_req_ok(u->payload, u->plen, &ptp)) return;
  pst.delay_req++;
  if (!stamped || !tb_locked() || !tb_ntp_cpts(rx_ts, -cal_rx_ns, &s, &f)) { pst.untimed++; return; }
  struct ptp_time t;
  ptp_from_ntp(s, f, PTP_UTC_OFFSET, &t);
  int n = ptp_delay_resp(msg, &ptp, u->payload, &t, 0);
  if (send(ptp_group_frame(msg, n, PTP_GENERAL_PORT))) pst.delay_resp++;
}

/* One request, one reply. The receive time is the request's hardware stamp;
 * the reply leaves at a set tick, so its own transmit field can say when. */
static void ntp(const struct udp_in* u, int stamped, uint32_t rx_ts) {
  uint8_t rsp[48];
  uint32_t t2s, t2f, t3s, t3f;
  ns.req++;
  if (!ntp_request_ok(u->payload, u->plen)) { ns.bad++; return; }
  struct ntp_peer* p = ntp_peer_for(u->src_ip);
  int32_t to_end = ntp_frame_ns(u->plen, nif->vid >= 0, (uint32_t)link.speed);
  int locked = tb_locked() && stamped && tb_ntp_cpts(rx_ts, to_end - cal_rx_ns, &t2s, &t2f);
  if (!locked) {
    ns.unlocked++;
    ntp_reply(rsp, u->payload, p, 0, 0, 0, 0, 65536);
    int len = build_udp(txb, mac, nif->ip, u->src_mac, u->src_ip, 123, u->sport, rsp, 48);
    udp_finish(txb);
    send(len);
    return;
  }
  uint32_t disp = (uint32_t)((tb_disp_ns() * 65536 + 500000000) / 1000000000);
  int il = ntp_reply(rsp, u->payload, p, 1, t2s, t2f, clk_last_sec(), disp ? disp : 1);
  if (!net_ok || !link.up) return;
  uint32_t tx_ts, target = 0, gap = 0;
  int tx_stamped, primed = 0;
  /* a basic reply says when it leaves: a primer shows where the MAC's grid is */
  int32_t lat = txg_ready(&nif->txg) ? nif->txg.lmin + TXG_PERIOD / 2 : TX_START_NS;
  if (!il && txg_ready(&nif->txg)) {
    int plen = build_discard(txb, mac, nif->ip, 0);
    if (send_soon(plen, &target, &tx_ts, &tx_stamped) == 2 && prut_last_txstart != INT32_MIN) {
      gap = txg_plan(&nif->txg, prut_last_txstart, TX_GAP_TICKS, &lat);
      primed = 1;
      st.tx_frames++;
      target += gap;
    }
  }
  if (!primed) target = prut_target(TX_LEAD_US);
  /* an unlocked clock was answered above: this cannot fail here */
  if (!il && tb_ntp_tsctr(target, (lat + cal_tx_ns) * NS_Q16, &t3s, &t3f)) {
    put32(rsp + 40, t3s);
    put32(rsp + 44, t3f);
  }
  int len = build_udp(txb, mac, nif->ip, u->src_mac, u->src_ip, 123, u->sport, rsp, 48);
  udp_finish(txb);
  /* an interleaved reply does not say when it leaves */
  int r = il ? send_soon(len, &target, &tx_ts, &tx_stamped)
             : send_at(len, target, &tx_ts, &tx_stamped);
  if (!r) { ns.unsent++; st.tx_err++; return; }
  st.tx_frames++;
  if (il) ns.il++; else ns.basic++;
  if (r == 2) ns.timed++; else ns.late++;
  if (r == 2 && prut_last_txstart != INT32_MIN) {
    if (primed) {
      txg_result(&nif->txg, lat, prut_last_txstart, gap);
      ns.primed++;
    } else {
      txg_learn(&nif->txg, prut_last_txstart);
      if (!il) ns.unprimed++;
    }
    if (!il) {
      int32_t e = prut_last_txstart - lat;
      /* us from the start of the last frame received before it, for the late ones */
      cpts_poll();
      uint32_t g = tx_stamped ? cpts_rx_before(tx_ts) / 250 : 65535;
      pred_log.rx_us[pred_log.n % PRED_LOG] = (uint16_t)(g > 65535 ? 65535 : g);
      pred_log.v[pred_log.n++ % PRED_LOG] = (int16_t)(e > 32767 ? 32767 : e < -32768 ? -32768 : e);
    }
  }
  /* what the next interleaved reply reports: the measured departure */
  if (tx_stamped && tb_ntp_cpts(tx_ts, cal_tx_ns, &t3s, &t3f)) ntp_sent(p, rsp, t3s, t3f);
  else {
    ns.unstamped++;
    /* no stamp: the time it was started for */
    if (tb_ntp_tsctr(target, (lat + cal_tx_ns) * NS_Q16, &t3s, &t3f)) ntp_sent(p, rsp, t3s, t3f);
  }
}

/* --- other servers, measured against this clock ------------------------- */

#define PROBE_MAX 4
#define PROBE_PORT 0xC400 /* our port for server i is this plus i */
struct probe_cfg { uint8_t ip[4]; uint8_t on_vlan; };
#ifdef CFG_PROBES
static const struct probe_cfg probe_cfg[] = CFG_PROBES;
#define NPROBE ((int)(sizeof probe_cfg / sizeof probe_cfg[0]))
_Static_assert(sizeof probe_cfg / sizeof probe_cfg[0] <= PROBE_MAX, "too many CFG_PROBES");
#else
static const struct probe_cfg probe_cfg[1];
#define NPROBE 0
#endif
static struct { struct ntpc c; uint8_t mac[6]; int have_mac, misses; } probe[PROBE_MAX];
static int probe_i;

static struct nif* probe_nif(int i) { return probe_cfg[i].on_vlan ? &vlan : &lan; }

/* Any ARP packet from a server we measure says where it is. */
static void arp_learn(const uint8_t* f, int len) {
  const uint8_t *m, *a;
  if (!arp_sender(f, len, &m, &a)) return;
  for (int i = 0; i < NPROBE; i++) {
    if (probe_nif(i) != nif || memcmp(a, probe_cfg[i].ip, 4) != 0) continue;
    memcpy(probe[i].mac, m, 6);
    probe[i].have_mac = 1;
  }
}

/* One request to server i, or an empty slot while this clock is no reference. */
static void probe_send(int i) {
  struct ntpc* c = &probe[i].c;
  uint8_t req[48];
  uint32_t at, ts, s = 0, f = 0;
  int stamped;
  /* a server that stopped answering may have a new Ethernet address */
  if (c->pending && ++probe[i].misses >= 5) {
    probe[i].have_mac = 0;
    probe[i].misses = 0;
  }
  nif = probe_nif(i);
  if (!net_ok || !link.up || !tb_locked() || tb_holdover()) {
    ntpc_skip(c);
  } else if (!probe[i].have_mac) {
    ntpc_skip(c);
    send(build_arp_request(txb, mac, nif->ip, probe_cfg[i].ip));
  } else {
    ntpc_request(c, req);
    int len = build_udp(txb, mac, nif->ip, probe[i].mac, probe_cfg[i].ip, (uint16_t)(PROBE_PORT + i), 123, req, 48);
    udp_finish(txb);
    int sent = send_soon(len, &at, &ts, &stamped);
    if (sent) st.tx_frames++;
    ntpc_sent(c, sent && stamped && tb_ntp_cpts(ts, cal_tx_ns, &s, &f), (uint64_t)s << 32 | f);
  }
  nif = &lan;
}

/* 1 if the datagram is for the client, whatever it is worth. */
static int probe_reply(const struct udp_in* u, int stamped, uint32_t ts) {
  int i = u->dport - PROBE_PORT;
  if (u->sport != 123 || i < 0 || i >= NPROBE) return 0;
  if (probe_nif(i) != nif || memcmp(u->src_ip, probe_cfg[i].ip, 4) != 0) return 1;
  uint32_t s = 0, f = 0;
  int32_t to_end = ntp_frame_ns(u->plen, nif->vid >= 0, (uint32_t)link.speed);
  int ok = stamped && tb_ntp_cpts(ts, to_end - cal_rx_ns, &s, &f);
  if (ntpc_reply(&probe[i].c, u->payload, u->plen, ok, (uint64_t)s << 32 | f)) probe[i].misses = 0;
  return 1;
}

static int probe_text(char* buf, int max) {
  struct ob o = {buf, buf + max};
  for (int i = 0; i < NPROBE; i++) {
    ob_s(&o, "target "); ob_d(&o, i);
    for (int k = 0; k < 4; k++) { ob_s(&o, k ? "." : " "); ob_d(&o, probe_cfg[i].ip[k]); }
    ob_s(&o, " "); ob_d(&o, probe[i].c.sent);
    ob_s(&o, " "); ob_d(&o, probe[i].c.ok);
    ob_s(&o, "\n");
    ntpc_text(&probe[i].c, i, &o);
  }
  return (int)(o.p - buf);
}

static void div_selftest(void) {
  volatile uint32_t a = 1000000007u, b = 12345u;
  volatile int32_t c = -1000000007, d = 12345;
  volatile uint64_t e = 0xFEDCBA9876543210ull, f = 1000000007ull;
  volatile int64_t g = -0x0123456789ABCDEFll, h = 1000003;
  ns.div_ok = a / b == 81004u && a % b == 5627u && c / d == -81004 && c % d == -5627 &&
              e / f == 18364758415ull && e % f == 939755815ull &&
              g / h == -81985283260ll && g % h == -637115ll;
}

static void stats_port(const struct udp_in* u) {
  int n;
  st.cmds++;
  switch (cmd_parse(u->payload, u->plen, CFG_CMD_TOKEN)) {
    case CMD_RESET:
      status_set(ST_CMD_RESET, 0);
      reset_at = ticks() + tick_hz / 10; /* the reply leaves first */
      reset_pending = 1;
      n = 6;
      memcpy(text, "reset\n", 6);
      break;
    case CMD_LINUX:
      status_linux();
      reset_at = ticks() + tick_hz / 10;
      reset_pending = 1;
      n = 6;
      memcpy(text, "linux\n", 6);
      break;
    case CMD_WDT_STOP:
      status_set(ST_CMD_WDT_STOP, WDT_TIMEOUT_S);
      wdt_feeding = 0;
      n = 9;
      memcpy(text, "wdt_stop\n", 9);
      break;
    case CMD_DENIED:
      st.denied++;
      n = 7;
      memcpy(text, "denied\n", 7);
      break;
    case CMD_CPTS:
      n = cpts_text(text, sizeof text);
      break;
    case CMD_SYNC:
      n = meas_text(text, sizeof text, 0);
      break;
    case CMD_DREQ:
      n = meas_text(text, sizeof text, 1);
      break;
    case CMD_PRU:
      n = prut_text(text, sizeof text);
      break;
    case CMD_PPS:
      n = prut_pps_text(text, sizeof text);
      break;
    case CMD_TB:
      n = tb_text(text, sizeof text);
      break;
    case CMD_LATCH:
      n = prut_latch_text(text, sizeof text);
      break;
    case CMD_TXSTART:
      n = prut_txstart_text(text, sizeof text);
      break;
    case CMD_NTP:
      n = ntp_text(text, sizeof text);
      break;
    case CMD_EXP_EVENTS:
      n = exp_events_text(text, sizeof text);
      break;
    case CMD_EXP_PAIRS:
      n = exp_pairs_text(text, sizeof text);
      break;
    case CMD_PRED:
      n = pred_text(text, sizeof text);
      break;
    case CMD_HOLD:
      n = tb_hold_text(text, sizeof text);
      break;
    case CMD_STORE:
      store_request();
      n = tb_hold_text(text, sizeof text);
      break;
    case CMD_PPS_IGNORE:
      tb_ignore_pps(cmd_seconds(u->payload, u->plen));
      n = tb_hold_text(text, sizeof text);
      break;
    case CMD_PROBE:
      n = probe_text(text, sizeof text);
      break;
    case CMD_CAL: {
      int32_t rx, tx;
      struct ob o = {text, text + sizeof text};
      if (cmd_cal(u->payload, u->plen, CFG_CMD_TOKEN, &rx, &tx)) cal_set(rx, tx);
      ob_kv(&o, "cal_rx_ns", cal_rx_ns);
      ob_kv(&o, "cal_tx_ns", cal_tx_ns);
      n = (int)(o.p - text);
      break;
    }
    default:
      snapshot();
      n = stats_text(text, sizeof text, &st, VERSION);
      break;
  }
  int len = build_udp(txb, mac, nif->ip, u->src_mac, u->src_ip, STATS_PORT, u->sport,
                      (const uint8_t*)text, n);
  udp_finish(txb);
  send(len);
}

/* The VLAN serves time and nothing else, and does not count as being spoken to. */
static void handle_vlan(const uint8_t* f, int len, int stamped, uint32_t ts) {
  struct udp_in u;
  nif = &vlan;
  arp_learn(f, len);
  switch (frame_classify(f, len, mac, nif->ip, &u)) {
    case F_ARP_REQ: send(build_arp_reply(txb, f, mac, nif->ip)); break;
    case F_ICMP_ECHO: send(build_icmp_reply(txb, f, len)); break;
    case F_UDP:
      if (u.dport == 123) ntp(&u, stamped, ts);
      else probe_reply(&u, stamped, ts);
      break;
    default: nif = &lan; return;
  }
  vlan_rx++;
  nif = &lan;
}

static void handle(const uint8_t* f, int len, int stamped, uint32_t ts) {
  struct udp_in u;
  int vid = vlan_id(f, len);
  if (vid >= 0) {
    if (vid == CFG_VLAN) handle_vlan(rxv, vlan_strip(rxv, f, len), stamped, ts);
    return;
  }
  arp_learn(f, len);
  switch (frame_classify(f, len, mac, nif->ip, &u)) {
    case F_ARP_REQ:
      st.arp++;
      send(build_arp_reply(txb, f, mac, nif->ip));
      break;
    case F_ICMP_ECHO:
      st.icmp++;
      last_peer_s = st.up_s;
      send(build_icmp_reply(txb, f, len));
      break;
    case F_UDP:
      /* an answer to our own question is not someone speaking to this board */
      if (probe_reply(&u, stamped, ts)) return;
      st.udp++;
      last_peer_s = st.up_s;
      if (u.dport == STATS_PORT) stats_port(&u);
      else if (u.dport == 123) ntp(&u, stamped, ts);
      else if (u.dport == PTP_EVENT_PORT) ptp_delay(&u, stamped, ts);
      break;
    default:
      /* a Delay_Req sent to the PTP group */
      if (CFG_PTP_DOMAIN >= 0 && frame_classify(f, len, ptp_group_mac, ptp_group_ip, &u) == F_UDP &&
          u.dport == PTP_EVENT_PORT)
        ptp_delay(&u, stamped, ts);
      return;
  }
  if (!st.rx_ours++) {
    status_again();
    status_set(ST_SERVING, 0);
  }
}

/* PTP's group, or this board */
static int rx_wanted(const uint8_t* f) {
  static const uint8_t ptp[6] = {0x01, 0x00, 0x5E, 0x00, 0x01, 0x81};
  return memcmp(f, mac, 6) == 0 || memcmp(f, ptp, 6) == 0;
}

static void net_poll(void) {
  /* bounded, so the watchdog and the clock keep their turn */
  for (int i = 0; i < 16; i++) {
    const uint8_t* f;
    int len = cpsw_rx(&f);
    if (len == 0) return;
    st.rx_frames++;
    last_rx_s = st.up_s;
    if (len < 0) {
      st.rx_err++;
    } else {
      /* every frame settles its event, in ring order; only frames sent to
       * this board or to a multicast group have their stamp looked for */
      uint32_t ts = 0;
      int stamped = 0;
      if (rx_wanted(f)) {
        stamped = cpts_rx_stamp(f, len, &ts);
        if (cpts_stamped(f, len)) {
          rx_stamp_want++;
          rx_stamp_got += (uint32_t)stamped;
        }
        meas_rx(f, len, stamped, ts);
      } else {
        cpts_rx_pass(f, len);
      }
      handle(f, len, stamped, ts);
    }
    cpsw_rx_done();
  }
}

static void net_init(void) {
  st.net_inits++;
  link = (struct link){0, 0, 0};
  uint32_t e = cpsw_init(mac);
  if (e) {
    st.net_fails++;
    st.net_err = e;
    status_set(ST_NET_FAIL, e);
    if (++net_tries >= NET_INIT_TRIES) {
      status_set(ST_NET_RESET, e);
      hw_warm_reset();
    }
    return;
  }
  cpts_init();
  cpts_have_last = 0;
  net_ok = 1;
  net_tries = 0;
  tx_fail_run = 0;
  status_set(ST_RUNNING, 0);
}

/* One frame of a reply's length that the switch throws away. */
static void learn(struct nif* n) {
  uint32_t at, t;
  int stamped;
  if (txg_ready(&n->txg)) return;
  nif = n;
  int dl = build_discard(txb, mac, nif->ip, NTP_FRAME_PAYLOAD);
  if (send_soon(dl, &at, &t, &stamped) == 2 && prut_last_txstart != INT32_MIN)
    txg_learn(&n->txg, prut_last_txstart);
  st.tx_frames++;
  nif = &lan;
}

/* Once a second: the counter's rate against the timer, and a Delay_Req. */
static void measure(void) {
  uint32_t t;
  if (cpts_now(&t)) {
    if (cpts_have_last) cpts_per_s = t - cpts_last;
    cpts_last = t;
    cpts_have_last = 1;
  } else {
    cpts_now_fail++;
    cpts_have_last = 0;
  }
  if (exp_second(st.up_s, tb_locked())) cpts_have_last = 0;
  prut_second();
  ptp_second();
  int stamped;
  /* until the ready time of a reply-sized frame is known: one a second that
   * the switch throws away */
  if (link.up) {
    learn(&lan);
    if (CFG_VLAN >= 0) learn(&vlan);
  }
  uint16_t seq;
  if (!link.up || !meas_dreq_due(&seq)) return;
#ifdef CFG_EXPERIMENT
  /* a primer 200 us ahead: does its start time foretell the next one's? */
  uint32_t target = prut_target(TX_LEAD_US);
  int32_t first = INT32_MIN;
  if (send_at(exp_build_primer(txb, mac, nif->ip), target, &t, &stamped)) {
    st.tx_frames++;
    first = prut_last_txstart;
  }
  target += 40000;
  int len = ptp_build_delay_req(txb, mac, nif->ip, CFG_MEAS_DOMAIN, seq);
  if (!send_at(len, target, &t, &stamped)) { st.tx_err++; return; }
#else
  uint32_t target;
  int len = ptp_build_delay_req(txb, mac, nif->ip, CFG_MEAS_DOMAIN, seq);
  if (!send_soon(len, &target, &t, &stamped)) { st.tx_err++; return; }
#endif
  st.tx_frames++;
  meas_dreq_sent(seq, stamped, t);
#ifdef CFG_EXPERIMENT
  if (first != INT32_MIN && prut_last_txstart != INT32_MIN) exp_pair(first, prut_last_txstart);
#endif
}

static void second(void) {
  st.up_s++;
  if (!net_ok) {
    if (st.up_s % 5 == 0) net_init();
  } else if (cpsw_link_poll(&link)) {
    st.link_changes++;
    if (link.up) {
      link_seen = 1;
      status_set(ST_LINK, (uint32_t)link.speed << 1 | (uint32_t)link.full);
      /* a new link: the PHY's clock relation is new */
      txg_reset(&lan.txg);
      txg_reset(&vlan.txg);
      announce = 3;
    } else {
      status_set(ST_RUNNING, 0);
    }
  }
  /* tells the switch and the neighbours where this address is */
  if (announce && link.up) {
    announce--;
    send(build_arp_announce(txb, mac, nif->ip, 60));
    if (CFG_VLAN >= 0) {
      nif = &vlan;
      send(build_arp_announce(txb, mac, nif->ip, 60));
      nif = &lan;
    }
  }
  tb_second();
  if (net_ok) measure();
  if (!st.rx_ours) {
    if (st.up_s > CFG_UNSERVED_RESET_S) {
      /* a network that never came up is not this image's fault */
      if (!link_seen) status_again();
      status_set(ST_PEER_RESET, st.up_s);
      hw_warm_reset();
    }
    return;
  }
  if (st.up_s - last_peer_s > CFG_PEER_IDLE_RESET_S) {
    status_set(ST_PEER_RESET, st.up_s);
    hw_warm_reset();
  }
  if (st.up_s - last_rx_s > CFG_RX_IDLE_RESET_S) {
    status_set(ST_IDLE_RESET, st.up_s);
    hw_warm_reset();
  }
}

void fw_main(void) {
  status_init();
  int e = hw_init();
  if (e) {
    /* without the time base nothing below can wait; let Linux have the board */
    status_set(ST_CLOCKS, (uint32_t)-e);
    hw_warm_reset();
  }
  status_set(ST_CLOCKS, tick_hz);
  st.rstst = PRM_RSTST;
  PRM_RSTST = st.rstst; /* it accumulates until cleared */
  st.prev0 = status_prev0;
  st.prev1 = status_prev1;
  st.wdt_timeout_s = WDT_TIMEOUT_S;
  e = wdt_start(WDT_TIMEOUT_S);
  if (e) {
    status_set(ST_WDT, 0x80000000u | (uint32_t)-e);
    hw_warm_reset();
  }
  wdt_feeding = 1;
  status_set(ST_WDT, WDT_TIMEOUT_S);

  uint32_t lo, hi;
  hw_mac_id(&lo, &hi);
  mac_from_id(mac, lo, hi);
  st.mac_from_efuse = (uint32_t)mac_usable(mac);
  if (!st.mac_from_efuse) {
    static const uint8_t fallback[6] = CFG_MAC;
    memcpy(mac, fallback, 6);
  }
  memcpy(st.mac, mac, 6);
  memcpy(st.ip, lan.ip, 4);
#ifdef CFG_MEAS_GM
  static const uint8_t gm[8] = CFG_MEAS_GM;
  meas_init(mac, gm);
#else
  meas_init(mac, 0);
#endif
  hw_pinmux_mii();
  status_set(ST_PINMUX, 0);
  net_init();
  div_selftest();
  cal_set(CAL_RX_NS, CAL_TX_NS);
  for (int i = 0; i < NPROBE; i++) ntpc_init(&probe[i].c, ticks() + 0x9E3779B9u * (uint32_t)(i + 1));
  tb_init();
  meas_set_clock(clock_of_cpts);
  ptp_port_init(&ptp, mac, (uint8_t)(CFG_PTP_DOMAIN < 0 ? 0 : CFG_PTP_DOMAIN));
  prut_init();

  uint32_t t_feed = ticks(), t_sec = t_feed;
  for (;;) {
    uint32_t now = ticks();
    if (wdt_feeding && (uint32_t)(now - t_feed) >= tick_hz / 4) {
      wdt_feed();
      t_feed = now;
    }
    if (net_ok) {
      cpts_poll();
      net_poll();
    }
    tb_poll();
    prut_poll();
    if ((uint32_t)(now - t_sec) >= tick_hz) {
      t_sec += tick_hz;
      second();
      probe_i = 0;
    }
    /* the servers one after another, an eighth of a second apart */
    if (probe_i < NPROBE && (uint32_t)(now - t_sec) >= (uint32_t)(probe_i + 1) * (tick_hz / 8)) probe_send(probe_i++);
    if (reset_pending && (int32_t)(now - reset_at) >= 0) hw_warm_reset();
  }
}
