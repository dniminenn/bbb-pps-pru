// SPDX-License-Identifier: MIT-0
// Host test for the parts with no hardware in them: make test
#include "cmd.h"
#include "config.h"
#include "eth.h"
#include "lib.h"
#include "meas.h"
#include "proto.h"
#include "ptpm.h"
#include "reg.h"
#include "status.h"
#include "tsq.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint64_t rng = 88172645463325252ull;
static uint64_t rnd64(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return rng; }

static void test_lib(void) {
  for (int i = 0; i < 1000000; i++) {
    uint64_t u = rnd64() >> (rnd64() & 63);
    uint32_t r;
    assert(div10_u64(u, &r) == u / 10 && r == u % 10);
  }
  uint32_t r;
  assert(div10_u64(~0ull, &r) == ~0ull / 10 && r == ~0ull % 10);
  char b[64];
  struct ob o = {b, b + sizeof b};
  ob_d(&o, -1234567890123LL);
  ob_s(&o, " ");
  ob_d(&o, 0);
  ob_s(&o, " ");
  ob_x(&o, 0xB4E70012u);
  *o.p = 0;
  assert(strcmp(b, "-1234567890123 0 b4e70012") == 0);
  /* output stops at the end of the buffer */
  struct ob s = {b, b + 3};
  ob_s(&s, "abcdef");
  assert(s.p == b + 3 && memcmp(b, "abc", 3) == 0);
}

static void test_proto(void) {
  const uint8_t mac[6] = {0x02, 0x00, 0x00, 0x00, 0x00, 0x01}, ip[4] = {192, 168, 1, 123};
  const uint8_t pmac[6] = {0x02, 0x00, 0x00, 0x00, 0x00, 0x02}, pip[4] = {192, 168, 1, 24};
  uint8_t f[128], g[128];
  /* RFC 1071 example */
  const uint8_t ex[8] = {0x00, 0x01, 0xf2, 0x03, 0xf4, 0xf5, 0xf6, 0xf7};
  assert(csum16(ex, 8, 0) == 0xddf2);

  /* a request from a peer to us */
  uint8_t req[48] = {0x23};
  for (int i = 40; i < 48; i++) req[i] = (uint8_t)(0xA0 + i);
  int len = build_udp(f, pmac, pip, mac, ip, 40000, STATS_PORT, req, 48);
  udp_finish(f);
  assert(len == 90);
  struct udp_in u;
  assert(frame_classify(f, len, mac, ip, &u) == F_UDP);
  assert(u.dport == STATS_PORT && u.sport == 40000 && u.plen == 48);
  assert(memcmp(u.src_mac, pmac, 6) == 0 && memcmp(u.src_ip, pip, 4) == 0);
  /* corrupt payload: checksum catches it */
  f[70] ^= 0x10;
  assert(frame_classify(f, len, mac, ip, &u) == F_NONE);
  f[70] ^= 0x10;
  /* someone else's MAC */
  f[5] ^= 1;
  assert(frame_classify(f, len, mac, ip, &u) == F_NONE);
  f[5] ^= 1;
  /* someone else's address */
  f[33] ^= 1;
  assert(frame_classify(f, len, mac, ip, &u) == F_NONE);
  f[33] ^= 1;
  /* a short one-byte request is padded to 60 and still parses */
  len = build_udp(f, pmac, pip, mac, ip, 40001, STATS_PORT, (const uint8_t*)"s", 1);
  udp_finish(f);
  assert(len == 60);
  assert(frame_classify(f, len, mac, ip, &u) == F_UDP && u.plen == 1 && u.payload[0] == 's');
  /* zero checksum means none was sent */
  f[40] = f[41] = 0;
  assert(frame_classify(f, len, mac, ip, &u) == F_UDP);

  /* ARP request for us, reply goes back to the asker */
  memset(f, 0, 60);
  memset(f, 0xFF, 6); memcpy(f + 6, pmac, 6); f[12] = 8; f[13] = 6;
  uint8_t* a = f + 14;
  a[1] = 1; a[2] = 8; a[4] = 6; a[5] = 4; a[7] = 1;
  memcpy(a + 8, pmac, 6); memcpy(a + 14, pip, 4); memcpy(a + 24, ip, 4);
  assert(frame_classify(f, 60, mac, ip, &u) == F_ARP_REQ);
  assert(build_arp_reply(g, f, mac, ip) == 60);
  assert(memcmp(g, pmac, 6) == 0 && g[21] == 2 && memcmp(g + 22, mac, 6) == 0);
  assert(memcmp(g + 28, ip, 4) == 0 && memcmp(g + 38, pip, 4) == 0);
  a[27] ^= 1; /* asking for another address */
  assert(frame_classify(f, 60, mac, ip, &u) == F_NONE);
  assert(build_arp_announce(g, mac, ip, 60) == 60 && g[0] == 0xFF && g[21] == 1);
  assert(memcmp(g + 28, ip, 4) == 0 && memcmp(g + 38, ip, 4) == 0);

  /* ping: an echo request of 64 bytes of ICMP, answered with the same data */
  memset(f, 0, sizeof f);
  memcpy(f, mac, 6); memcpy(f + 6, pmac, 6); f[12] = 8; f[13] = 0;
  uint8_t* h = f + 14;
  h[0] = 0x45; h[3] = 84; h[8] = 64; h[9] = 1;
  memcpy(h + 12, pip, 4); memcpy(h + 16, ip, 4);
  uint16_t c = (uint16_t)~csum16(h, 20, 0);
  h[10] = (uint8_t)(c >> 8); h[11] = (uint8_t)c;
  uint8_t* p = h + 20;
  p[0] = 8; p[4] = 0x12; p[5] = 0x34; p[7] = 1;
  for (int i = 8; i < 64; i++) p[i] = (uint8_t)i;
  c = (uint16_t)~csum16(p, 64, 0);
  p[2] = (uint8_t)(c >> 8); p[3] = (uint8_t)c;
  assert(frame_classify(f, 98, mac, ip, &u) == F_ICMP_ECHO);
  assert(build_icmp_reply(g, f, 98) == 98);
  uint8_t* gh = g + 14;
  assert(memcmp(g, pmac, 6) == 0 && memcmp(g + 6, mac, 6) == 0);
  assert(memcmp(gh + 12, ip, 4) == 0 && memcmp(gh + 16, pip, 4) == 0);
  assert(gh[20] == 0 && csum16(gh + 20, 64, 0) == 0xFFFF && csum16(gh, 20, 0) == 0xFFFF);
  assert(memcmp(gh + 24, p + 4, 60) == 0);
  /* a bad ICMP checksum gets no answer */
  p[10] ^= 1;
  assert(frame_classify(f, 98, mac, ip, &u) == F_NONE);
}

static const uint8_t t_mac[6] = {0xB8, 0x3D, 0xF6, 0x01, 0xD9, 0xA0};
static const uint8_t t_ip[4] = {192, 168, 0, 23};

static void test_vlan(void) {
  uint8_t raw[VLAN_TAG + 64], out[64];
  uint8_t* f = raw + VLAN_TAG;
  for (int i = 0; i < 60; i++) f[i] = (uint8_t)i;
  f[12] = 0x08;
  f[13] = 0x00;
  assert(vlan_id(f, 60) == -1);
  uint8_t* t = vlan_push(f, 10);
  assert(t == raw && vlan_id(t, 64) == 10);
  assert(t[0] == 0 && t[11] == 11 && t[12] == 0x81 && t[13] == 0x00 && t[14] == 0 && t[15] == 10);
  assert(t[16] == 0x08 && t[17] == 0x00 && t[18] == 14 && t[63] == 59);
  /* priority bits are not part of the number */
  t[14] = 0xE0 | 0x0F;
  assert(vlan_id(t, 64) == 0xF00 + 10);
  assert(vlan_strip(out, t, 64) == 60);
  for (int i = 0; i < 60; i++) assert(out[i] == (i == 12 ? 0x08 : i == 13 ? 0x00 : i));
  assert(vlan_id(t, 17) == -1);
}

static void test_arp(void) {
  static const uint8_t mac[6] = {2, 0, 0, 0, 0, 1}, ip[4] = {10, 0, 0, 1}, peer[4] = {10, 0, 0, 9};
  uint8_t req[64], rep[64];
  const uint8_t *m, *a;
  assert(build_arp_request(req, mac, ip, peer) == 60);
  assert(req[0] == 0xFF && req[5] == 0xFF && req[12] == 0x08 && req[13] == 0x06 && req[21] == 1);
  assert(memcmp(req + 38, peer, 4) == 0);
  assert(arp_sender(req, 60, &m, &a) && memcmp(m, mac, 6) == 0 && memcmp(a, ip, 4) == 0);
  /* the peer answers it as this code would */
  static const uint8_t pmac[6] = {2, 0, 0, 0, 0, 9};
  assert(frame_classify(req, 60, pmac, peer, &(struct udp_in){0}) == F_ARP_REQ);
  assert(build_arp_reply(rep, req, pmac, peer) == 60 && rep[21] == 2);
  assert(arp_sender(rep, 60, &m, &a) && memcmp(m, pmac, 6) == 0 && memcmp(a, peer, 4) == 0);
  assert(!arp_sender(rep, 41, &m, &a));
  rep[12] = 0x08; rep[13] = 0x00;
  assert(!arp_sender(rep, 60, &m, &a));
}

static void test_discard(void) {
  uint8_t f[128];
  for (int plen = 0; plen <= 48; plen += 48) {
    int len = build_discard(f, t_mac, t_ip, plen);
    assert(len == (plen ? 90 : 60));
    static const uint8_t ctl[6] = {0x01, 0x80, 0xC2, 0x00, 0x00, 0x01};
    assert(memcmp(f, ctl, 6) == 0 && memcmp(f + 6, t_mac, 6) == 0 && f[12] == 8 && f[13] == 0);
    const uint8_t* h = f + ETH_HDR;
    assert(h[0] == 0x45 && h[8] == 1 && csum16(h, 20, 0) == 0xFFFF);
    assert((h[2] << 8 | h[3]) == 28 + plen && (h[24] << 8 | h[25]) == 8 + plen);
    uint32_t ps = 17 + 8 + (uint32_t)plen;
    for (int i = 12; i < 20; i += 2) ps += (uint32_t)(h[i] << 8 | h[i + 1]);
    assert(csum16(h + 20, 8 + plen, ps) == 0xFFFF);
  }
}

static void test_cmd(void) {
  const char* tok = "hunter2";
  assert(cmd_parse((const uint8_t*)"s", 1, tok) == CMD_STATS);
  assert(cmd_parse((const uint8_t*)"s\n", 2, tok) == CMD_STATS);
  assert(cmd_parse((const uint8_t*)"", 0, tok) == CMD_STATS);
  assert(cmd_parse((const uint8_t*)"x", 1, tok) == CMD_STATS);
  assert(cmd_parse((const uint8_t*)"c\n", 2, tok) == CMD_CPTS);
  assert(cmd_parse((const uint8_t*)"m", 1, tok) == CMD_SYNC);
  assert(cmd_parse((const uint8_t*)"d", 1, tok) == CMD_DREQ);
  assert(cmd_parse((const uint8_t*)"cc", 2, tok) == CMD_STATS);
  assert(cmd_parse((const uint8_t*)"R hunter2", 9, tok) == CMD_RESET);
  assert(cmd_parse((const uint8_t*)"R hunter2\n", 10, tok) == CMD_RESET);
  assert(cmd_parse((const uint8_t*)"W hunter2", 9, tok) == CMD_WDT_STOP);
  assert(cmd_parse((const uint8_t*)"h", 1, tok) == CMD_HOLD);
  assert(cmd_parse((const uint8_t*)"o", 1, tok) == CMD_PROBE);
  assert(cmd_parse((const uint8_t*)"S hunter2", 9, tok) == CMD_STORE);
  assert(cmd_parse((const uint8_t*)"S hunter3", 9, tok) == CMD_DENIED);
  assert(cmd_parse((const uint8_t*)"S", 1, tok) == CMD_DENIED);
  assert(cmd_parse((const uint8_t*)"L hunter2", 9, tok) == CMD_LINUX);
  assert(cmd_parse((const uint8_t*)"L hunter3", 9, tok) == CMD_DENIED);
  assert(cmd_parse((const uint8_t*)"L", 1, tok) == CMD_DENIED);
  assert(cmd_parse((const uint8_t*)"H hunter2 600\n", 14, tok) == CMD_PPS_IGNORE);
  assert(cmd_seconds((const uint8_t*)"H hunter2 600\n", 14) == 600);
  assert(cmd_parse((const uint8_t*)"H hunter2 0", 11, tok) == CMD_PPS_IGNORE);
  assert(cmd_seconds((const uint8_t*)"H hunter2 0", 11) == 0);
  assert(cmd_parse((const uint8_t*)"H hunter2 86400", 15, tok) == CMD_PPS_IGNORE);
  assert(cmd_parse((const uint8_t*)"H hunter2 86401", 15, tok) == CMD_DENIED);
  assert(cmd_parse((const uint8_t*)"H hunter2", 9, tok) == CMD_DENIED);
  assert(cmd_parse((const uint8_t*)"H hunter2 ", 10, tok) == CMD_DENIED);
  assert(cmd_parse((const uint8_t*)"H hunter2 6x", 12, tok) == CMD_DENIED);
  assert(cmd_parse((const uint8_t*)"H hunter2600", 12, tok) == CMD_DENIED);
  assert(cmd_parse((const uint8_t*)"H hunter3 600", 13, tok) == CMD_DENIED);
  assert(cmd_parse((const uint8_t*)"H 600", 5, tok) == CMD_DENIED);
  assert(cmd_parse((const uint8_t*)"R hunter2 1", 11, tok) == CMD_DENIED);
  int32_t rx = 0, tx = 0;
  assert(cmd_parse((const uint8_t*)"C hunter2 970 0\n", 16, tok) == CMD_CAL);
  assert(cmd_cal((const uint8_t*)"C hunter2 970 0\n", 16, tok, &rx, &tx) && rx == 970 && tx == 0);
  assert(cmd_parse((const uint8_t*)"C hunter2 -15 200", 17, tok) == CMD_CAL);
  assert(cmd_cal((const uint8_t*)"C hunter2 -15 200", 17, tok, &rx, &tx) && rx == -15 && tx == 200);
  assert(cmd_parse((const uint8_t*)"C hunter2 999999 -999999", 24, tok) == CMD_CAL);
  assert(cmd_parse((const uint8_t*)"C hunter2 1000000 0", 19, tok) == CMD_DENIED);
  assert(cmd_parse((const uint8_t*)"C hunter2 970", 13, tok) == CMD_DENIED);
  assert(cmd_parse((const uint8_t*)"C hunter2 970 0 1", 17, tok) == CMD_DENIED);
  assert(cmd_parse((const uint8_t*)"C hunter2 970 x", 15, tok) == CMD_DENIED);
  assert(cmd_parse((const uint8_t*)"C hunter2 - 0", 13, tok) == CMD_DENIED);
  assert(cmd_parse((const uint8_t*)"C hunter2", 9, tok) == CMD_DENIED);
  assert(cmd_parse((const uint8_t*)"C hunter3 970 0", 15, tok) == CMD_DENIED);
  assert(cmd_parse((const uint8_t*)"C", 1, tok) == CMD_DENIED);
  /* one-byte state changes, wrong, short, long and prefixed tokens */
  assert(cmd_parse((const uint8_t*)"R", 1, tok) == CMD_DENIED);
  assert(cmd_parse((const uint8_t*)"W", 1, tok) == CMD_DENIED);
  assert(cmd_parse((const uint8_t*)"R hunter3", 9, tok) == CMD_DENIED);
  assert(cmd_parse((const uint8_t*)"R hunter", 8, tok) == CMD_DENIED);
  assert(cmd_parse((const uint8_t*)"R hunter22", 10, tok) == CMD_DENIED);
  assert(cmd_parse((const uint8_t*)"Rxhunter2", 9, tok) == CMD_DENIED);
  assert(cmd_parse((const uint8_t*)"R hunter2\n\n", 11, tok) == CMD_DENIED);
  /* the token is not a C string inside the datagram */
  assert(cmd_parse((const uint8_t*)"R hunter2\0", 10, tok) == CMD_DENIED);

  assert(strcmp(reset_reason(0x11), "wdt1") == 0);
  assert(strcmp(reset_reason(0x03), "warm_sw") == 0);
  assert(strcmp(reset_reason(0x21), "external_warm") == 0);
  assert(strcmp(reset_reason(0x200), "icepick") == 0);
  assert(strcmp(reset_reason(0x01), "cold") == 0);
  assert(strcmp(reset_reason(0), "none") == 0);

  struct fw_stats s;
  memset(&s, 0, sizeof s);
  s.up_s = 4000000000u;
  s.link = 1; s.speed = 100; s.full_duplex = 1;
  const uint8_t m[6] = {0xd0, 0x39, 0x72, 0x01, 0xab, 0x0f};
  memcpy(s.mac, m, 6);
  s.ip[0] = 192; s.ip[1] = 168; s.ip[2] = 0; s.ip[3] = 23;
  s.rx_frames = 7; s.rstst = RSTST_WDT1; s.prev0 = status_word(ST_FAULT | FAULT_DABT);
  s.phy_id = 0x0007C0F1;
  static char t[1400];
  int n = stats_text(t, sizeof t - 1, &s, "abc123");
  t[n] = 0;
  assert(n > 0 && n < 1400 && t[n - 1] == '\n');
  assert(strstr(t, "version abc123\n") == t);
  assert(strstr(t, "\nup_s 4000000000\n"));
  assert(strstr(t, "\nlink 1\nspeed_mbps 100\nfull_duplex 1\n"));
  assert(strstr(t, "\nmac d0:39:72:01:ab:0f\n"));
  assert(strstr(t, "\nip 192.168.0.23\n"));
  assert(strstr(t, "\nrx_frames 7\n"));
  assert(strstr(t, "\nphy_id 0x0007c0f1\n"));
  assert(strstr(t, "\nreset_reason wdt1\n"));
  assert(strstr(t, "\nprev_status 0xb4e700e4\n"));
  /* every line is "key value" */
  for (char* l = t; *l;) {
    char* e = strchr(l, '\n');
    int spaces = 0;
    for (char* q = l; q < e; q++) spaces += *q == ' ';
    assert(spaces == 1 && l[0] != ' ' && e[-1] != ' ');
    l = e + 1;
  }
}

/* bits hi..lo of a 72-bit ALE entry */
static uint32_t field(const uint32_t w[3], int hi, int lo) {
  uint32_t v = 0;
  for (int b = hi; b >= lo; b--) v = v << 1 | ((w[b / 32] >> (b % 32)) & 1);
  return v;
}

static void test_eth(void) {
  const uint8_t m[6] = {0xd0, 0x39, 0x72, 0x01, 0xab, 0x0f};
  uint32_t w[3];
  ale_ucast(w, m, 0);
  /* Table 14-13 */
  assert(field(w, 47, 40) == 0xd0 && field(w, 7, 0) == 0x0f);
  assert(field(w, 47, 24) == 0xd03972 && field(w, 23, 0) == 0x01ab0f);
  assert(field(w, 61, 60) == 1 && field(w, 63, 62) == 0);
  assert(field(w, 65, 64) == 0 && field(w, 67, 66) == 0 && field(w, 71, 68) == 0);
  assert(field(w, 59, 48) == 0 && w[2] < 256);
  ale_ucast(w, m, 2);
  assert(field(w, 67, 66) == 2);

  const uint8_t bc[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
  ale_mcast(w, bc, 1, 0);
  /* Table 14-11: bit 40, the group bit, is set for broadcast */
  assert(field(w, 47, 24) == 0xFFFFFFu && field(w, 23, 0) == 0xFFFFFFu && field(w, 40, 40) == 1);
  assert(field(w, 61, 60) == 1 && field(w, 63, 62) == 3);
  assert(field(w, 64, 64) == 0 && field(w, 65, 65) == 0 && field(w, 68, 66) == 1);
  assert(field(w, 71, 69) == 0 && field(w, 59, 48) == 0);
  ale_mcast(w, bc, 7, 1);
  assert(field(w, 68, 66) == 7 && field(w, 65, 65) == 1);

  /* MAC_ID0: hi bits 7:0 are byte 0, lo bits 15:8 byte 5 (9.3.1.24/25) */
  uint8_t mac[6];
  mac_from_id(mac, 0x0000ABCDu, 0x12345678u);
  const uint8_t want[6] = {0x78, 0x56, 0x34, 0x12, 0xCD, 0xAB};
  assert(memcmp(mac, want, 6) == 0);
  uint32_t lo, hi;
  mac_to_sa(mac, &lo, &hi);
  assert(hi == 0x12345678u && lo == 0xABCDu);
  assert(mac_usable(m));
  const uint8_t zero[6] = {0}, group[6] = {0x01, 0, 0x5e, 0, 0, 1};
  assert(!mac_usable(zero) && !mac_usable(group) && !mac_usable(bc));

  int full;
  assert(phy_resolve(0x01E1, 0x45E1, &full) == 100 && full);
  assert(phy_resolve(0x01E1, 0x00A1, &full) == 100 && !full);
  assert(phy_resolve(0x0061, 0x01E1, &full) == 10 && full);
  assert(phy_resolve(0x01E1, 0x0021, &full) == 10 && !full);
  assert(phy_resolve(0x01E1, 0x0001, &full) == 0 && !full);

  /* 16 s of 32768 Hz up to the overflow at 2^32 */
  assert(wdt_load(16) == 0xFFF80000u && (uint64_t)0x100000000ull - wdt_load(16) == 16 * 32768);

  assert(status_valid(status_word(ST_LINK)) && (status_word(ST_LINK) & 0xFFFF) == ST_LINK);
  assert(!status_valid(0) && !status_valid(0xFFFFFFFFu));
}

static void test_tsq(void) {
  static struct tsq q;
  uint32_t ts = 0;
  /* in order */
  tsq_put(&q, 100, 1);
  tsq_put(&q, 200, 2);
  assert(tsq_take(&q, 1, &ts) && ts == 100);
  assert(tsq_take(&q, 2, &ts) && ts == 200 && q.in_order == 2 && tsq_len(&q) == 0);
  /* an event whose frame never arrived is skipped by the next taker */
  tsq_put(&q, 300, 3);
  tsq_put(&q, 400, 4);
  assert(tsq_take(&q, 4, &ts) && ts == 400 && q.resynced == 1 && tsq_len(&q) == 0);
  /* a frame with no event takes nothing and leaves the next frame's event */
  tsq_put(&q, 500, 6);
  assert(!tsq_take(&q, 5, &ts) && q.missed == 1 && tsq_len(&q) == 1);
  assert(tsq_take(&q, 6, &ts) && ts == 500);
  /* pass only ever takes the oldest event */
  tsq_put(&q, 600, 7);
  tsq_put(&q, 700, 0);
  tsq_pass(&q, 0);
  assert(q.pass_miss == 1 && tsq_len(&q) == 2);
  assert(tsq_take(&q, 7, &ts) && ts == 600);
  tsq_pass(&q, 0);
  assert(q.pass_miss == 1 && tsq_len(&q) == 0);
  /* full: the oldest goes, the newest stay findable */
  for (int i = 0; i < TSQ_N + 5; i++) tsq_put(&q, 1000u + (uint32_t)i, (uint16_t)(100 + i));
  assert(tsq_len(&q) == TSQ_N && q.dropped == 5);
  assert(!tsq_take(&q, 104, &ts));
  assert(tsq_take(&q, (uint16_t)(100 + TSQ_N + 4), &ts) && ts == 1000u + TSQ_N + 4);
  assert(tsq_len(&q) == 0);
  /* indices wrap */
  q.head = q.tail = 0xFFFFFFFEu;
  for (int i = 0; i < 4; i++) tsq_put(&q, (uint32_t)i, (uint16_t)i);
  for (int i = 0; i < 4; i++) assert(tsq_take(&q, (uint16_t)i, &ts) && ts == (uint32_t)i);
}

static const uint8_t gm_mac[6] = {0x00, 0x1B, 0x21, 1, 2, 3};
static const uint8_t gm_ip[4] = {192, 168, 0, 9};

static int mk_ptp(uint8_t* out, int type, int two_step, int domain, uint16_t seq, uint32_t sec,
                  uint32_t ns, int32_t corr_ns, const uint8_t* req) {
  static const uint8_t grp_mac[6] = {0x01, 0x00, 0x5E, 0x00, 0x01, 0x81};
  static const uint8_t grp_ip[4] = {224, 0, 1, 129};
  uint8_t p[54];
  int n = type == PTP_DELAY_RESP ? 54 : 44;
  memset(p, 0, sizeof p);
  p[0] = (uint8_t)type;
  p[1] = 2;
  p[3] = (uint8_t)n;
  p[4] = (uint8_t)domain;
  p[6] = two_step ? 2 : 0;
  put32(p + 10, (uint32_t)corr_ns);
  ptp_port_id(p + 20, gm_mac);
  p[30] = (uint8_t)(seq >> 8);
  p[31] = (uint8_t)seq;
  put32(p + 36, sec);
  put32(p + 40, ns);
  if (req) memcpy(p + 44, req, 10);
  int port = type < 8 ? PTP_EVENT_PORT : PTP_GENERAL_PORT;
  int len = build_udp(out, gm_mac, gm_ip, grp_mac, grp_ip, (uint16_t)port, (uint16_t)port, p, n);
  udp_finish(out);
  return len;
}

static void test_ptpm(void) {
  uint8_t f[128], id[10];
  struct ptp_msg m;
  ptp_port_id(id, t_mac);
  static const uint8_t want_id[10] = {0xB8, 0x3D, 0xF6, 0xFF, 0xFE, 0x01, 0xD9, 0xA0, 0, 1};
  assert(memcmp(id, want_id, 10) == 0);

  int len = ptp_build_delay_req(f, t_mac, t_ip, 0, 0x1234);
  assert(len == UDP_PAYLOAD + 44);
  static const uint8_t grp_mac[6] = {0x01, 0x00, 0x5E, 0x00, 0x01, 0x81};
  assert(memcmp(f, grp_mac, 6) == 0 && memcmp(f + 6, t_mac, 6) == 0);
  const uint8_t* h = f + ETH_HDR;
  assert(h[8] == 1 && csum16(h, 20, 0) == 0xFFFF);
  assert(h[16] == 224 && h[17] == 0 && h[18] == 1 && h[19] == 129);
  /* UDP checksum over the pseudo header */
  uint32_t ps = 17 + 52;
  for (int i = 12; i < 20; i += 2) ps += (uint32_t)(h[i] << 8 | h[i + 1]);
  assert(csum16(h + 20, 52, ps) == 0xFFFF);
  assert(ptp_parse(f, len, 0, &m) && m.type == PTP_DELAY_REQ && m.seq == 0x1234);
  assert(memcmp(m.src, want_id, 10) == 0);
  assert(!ptp_parse(f, len, 1, &m));       /* another domain */
  assert(!ptp_parse(f, len - 1, 0, &m));   /* cut short */
  f[UDP_PAYLOAD + 1] = 1;                  /* PTPv1 */
  assert(!ptp_parse(f, len, 0, &m));

  len = mk_ptp(f, PTP_FOLLOW_UP, 0, 0, 77, 1796400000u, 999999999u, -5, 0);
  assert(ptp_parse(f, len, 0, &m) && m.type == PTP_FOLLOW_UP && m.seq == 77);
  assert(m.sec == 1796400000u && m.ns == 999999999u && m.corr_ns == -5 && !m.two_step);
  len = mk_ptp(f, PTP_DELAY_RESP, 0, 0, 9, 5, 6, 0, id);
  assert(ptp_parse(f, len, 0, &m) && m.type == PTP_DELAY_RESP && memcmp(m.req, id, 10) == 0);
  f[UDP_PAYLOAD] = 0x0B; /* Announce */
  assert(!ptp_parse(f, len, 0, &m));
  /* a UDP frame to another port */
  len = build_udp(f, gm_mac, gm_ip, t_mac, t_ip, 123, 123, 0, 48);
  assert(!ptp_parse(f, len, 0, &m));
}

static int test_clock_fn(uint32_t cpts, uint32_t* s, uint32_t* f) {
  *s = 77;
  *f = cpts + 1;
  return 1;
}

static void test_meas(void) {
  uint8_t f[128], id[10];
  char text[1472];
  uint16_t seq;
  int len;
  /* pinned to another grandmaster: this one is not heard */
  static const uint8_t other_gm[8] = {1, 2, 3, 4, 5, 6, 7, 8};
  meas_init(t_mac, other_gm);
  len = mk_ptp(f, PTP_SYNC, 1, CFG_MEAS_DOMAIN, 10, 0, 0, 0, 0);
  meas_rx(f, len, 1, 5000);
  assert(meas_get_stats()->syncs == 0 && !meas_dreq_due(&seq));
  meas_init(t_mac, 0);
  ptp_port_id(id, t_mac);
  const struct meas_stats* s = meas_get_stats();
  assert(!meas_dreq_due(&seq)); /* no grandmaster heard */

  /* Sync then Follow_Up */
  len = mk_ptp(f, PTP_SYNC, 1, CFG_MEAS_DOMAIN, 10, 0, 0, 0, 0);
  meas_rx(f, len, 1, 5000);
  len = mk_ptp(f, PTP_FOLLOW_UP, 0, CFG_MEAS_DOMAIN, 10, 1796400000u, 123456789u, 3, 0);
  meas_rx(f, len, 0, 0);
  assert(s->syncs == 1 && s->follow_ups == 1 && s->sync_pairs == 1);
  int n = meas_text(text, sizeof text, 0);
  text[n] = 0;
  assert(strcmp(text, "0 10 5000 1796400000 123456789 3 0 0\n") == 0);
  /* a Follow_Up for another Sync, and a Sync that had no stamp */
  len = mk_ptp(f, PTP_SYNC, 1, CFG_MEAS_DOMAIN, 11, 0, 0, 0, 0);
  meas_rx(f, len, 1, 6000);
  len = mk_ptp(f, PTP_FOLLOW_UP, 0, CFG_MEAS_DOMAIN, 12, 1, 2, 0, 0);
  meas_rx(f, len, 0, 0);
  len = mk_ptp(f, PTP_SYNC, 1, CFG_MEAS_DOMAIN, 13, 0, 0, 0, 0);
  meas_rx(f, len, 0, 0);
  len = mk_ptp(f, PTP_FOLLOW_UP, 0, CFG_MEAS_DOMAIN, 13, 1, 2, 0, 0);
  meas_rx(f, len, 0, 0);
  assert(s->sync_pairs == 1 && s->sync_unstamped == 1);

  /* Delay_Req and its Delay_Resp */
  meas_set_clock(test_clock_fn);
  assert(meas_dreq_due(&seq));
  meas_dreq_sent(seq, 1, 7000);
  len = mk_ptp(f, PTP_DELAY_RESP, 0, CFG_MEAS_DOMAIN, seq, 1796400001u, 5, 0, id);
  meas_rx(f, len, 0, 0);
  assert(s->dreq_sent == 1 && s->dresp == 1 && s->dreq_pairs == 1);
  n = meas_text(text, sizeof text, 1);
  text[n] = 0;
  assert(strcmp(text, "0 1 7000 1796400001 5 0 77 7001\n") == 0);
  /* a Delay_Resp meant for another clock, and one after an unstamped request */
  uint8_t other[10];
  memcpy(other, id, 10);
  other[7] ^= 1;
  len = mk_ptp(f, PTP_DELAY_RESP, 0, CFG_MEAS_DOMAIN, seq, 1, 2, 0, other);
  meas_rx(f, len, 0, 0);
  assert(s->dresp == 1);
  assert(meas_dreq_due(&seq));
  meas_dreq_sent(seq, 0, 0);
  len = mk_ptp(f, PTP_DELAY_RESP, 0, CFG_MEAS_DOMAIN, seq, 1, 2, 0, id);
  meas_rx(f, len, 0, 0);
  assert(s->dresp == 2 && s->dreq_pairs == 1 && s->dreq_unstamped == 1);

  /* the log keeps the newest MEAS_LOG pairs and a page holds them all */
  for (uint32_t i = 0; i < MEAS_LOG + 3; i++) {
    len = mk_ptp(f, PTP_SYNC, 1, CFG_MEAS_DOMAIN, (uint16_t)(60000 + i), 0, 0, 0, 0);
    meas_rx(f, len, 1, 4294967295u);
    len = mk_ptp(f, PTP_FOLLOW_UP, 0, CFG_MEAS_DOMAIN, (uint16_t)(60000 + i), 4294967295u,
                 999999999u, -2147483647 - 1, 0);
    meas_rx(f, len, 0, 0);
  }
  n = meas_text(text, sizeof text, 0);
  text[n] = 0;
  int lines = 0;
  for (int i = 0; i < n; i++) lines += text[i] == '\n';
  assert(lines == MEAS_LOG && text[n - 1] == '\n');
  assert(strncmp(text, "4 60003 4294967295 4294967295 999999999 -2147483648 77 0\n", 57) == 0);
  assert(n <= 1472);

  /* the grandmaster falls silent: no more requests */
  int due = 1;
  for (int i = 0; i < 12; i++) due = meas_dreq_due(&seq);
  assert(!due);
}

int main(void) {
  setvbuf(stdout, NULL, _IONBF, 0);
  test_lib();
  test_proto();
  test_cmd();
  test_eth();
  test_vlan();
  test_arp();
  test_discard();
  test_tsq();
  test_ptpm();
  test_meas();
  puts("host tests passed");
  return 0;
}
