// SPDX-License-Identifier: MIT-0
#include "pru.h"
#include "pru_images.h"
#include "pru_reg.h"

_Static_assert(P0_MAGIC == P1_MAGIC && P0_ALIVE == P1_ALIVE, "check_alive reads both alike");

#define SPIN 1000000 /* device reads: far longer than any wait below needs */

static volatile uint32_t* const dram0 = (volatile uint32_t*)PRU_ICSS_DRAM0;
static volatile uint32_t* const dram1 = (volatile uint32_t*)PRU_ICSS_DRAM1;

static volatile uint32_t* ctrl(int core) {
  return (volatile uint32_t*)(core ? PRU_ICSS_PRU1_CTRL : PRU_ICSS_PRU0_CTRL);
}

static int wait_bits(volatile uint32_t* r, uint32_t mask, uint32_t want) {
  for (int i = 0; i < SPIN; i++)
    if ((*r & mask) == want) return 0;
  return -1;
}

static void pads(void) {
  /* as overlays/PRU-PPS-ECAP-00A0.dts: 0x35, 0x35, 0x2f */
  PRU_CTRL_CONF(PRU_CONF_GPMC_AD15) = PRU_PAD_RXACTIVE | PRU_PAD_PULLUP | 5u;
  PRU_CTRL_CONF(PRU_CONF_XDMA_EVENT_INTR1) = PRU_PAD_RXACTIVE | PRU_PAD_PULLUP | 5u;
  PRU_CTRL_CONF(PRU_CONF_MCASP0_AXR1) = PRU_PAD_RXACTIVE | PRU_PAD_PULL_OFF | 7u;
}

static int halt(int core) {
  volatile uint32_t* c = ctrl(core);
  *c &= ~PRU_CTRL_EN;
  return wait_bits(c, PRU_CTRL_RUNSTATE, 0) ? -PRU_E_HALT : 0;
}

static int load(int core) {
  const uint32_t* text = core ? pru1_text : pru0_text;
  uint32_t words = core ? pru1_text_words : pru0_text_words;
  volatile uint32_t* iram = (volatile uint32_t*)(core ? PRU_ICSS_IRAM1 : PRU_ICSS_IRAM0);
  volatile uint32_t* dram = core ? dram1 : dram0;
  if (words > PRU_IRAM_SIZE / 4) return -PRU_E_IMAGE;
  for (uint32_t i = 0; i < words; i++) iram[i] = text[i];
  for (uint32_t i = 0; i < words; i++)
    if (iram[i] != text[i]) return -PRU_E_IMAGE;
  /* the data image is all zero: each program writes its own header */
  for (uint32_t i = 0; i < PRU_DRAM_SIZE / 4; i++) dram[i] = 0;
  return 0;
}

static void start(int core) {
  /* SOFT_RST_N low with EN: reset to PCTR_RST_VAL (0) and run, as Linux pru_rproc_start */
  *ctrl(core) = PRU_CTRL_EN | PRU_CTRL_CTR_EN;
}

/* magic, then the alive word moving */
static int check_alive(int core) {
  volatile uint32_t* dram = core ? dram1 : dram0;
  uint32_t magic = core ? P1_MAGIC_VAL : P0_MAGIC_VAL;
  if (wait_bits(&dram[P0_MAGIC / 4], 0xFFFFFFFFu, magic)) return -1;
  uint32_t a = dram[P0_ALIVE / 4];
  for (int i = 0; i < SPIN; i++)
    if (dram[P0_ALIVE / 4] != a) return 0;
  return -1;
}

static int run(int core) {
  int e = halt(core);
  if (!e) e = load(core);
  if (e) return e;
  start(core);
  if (check_alive(core)) return core ? -PRU_E_PRU1 : -PRU_E_PRU0;
  if (core) {
    if (dram1[P1_OCP_OK / 4] != 1) return -PRU_E_OCP;
    uint32_t seq = pru_ping();
    struct pru_res r;
    int i;
    for (i = 0; i < SPIN && !pru_poll(seq, &r); i++) {}
    if (!seq || i == SPIN || r.status != P1_ST_OK) return -PRU_E_PING;
  }
  return 0;
}

int pru_init(void) {
  pads();
  PRU_RM_PER_RSTCTRL |= PRU_ICSS_LRST;
  if (PRU_CLKSEL_ICSS_OCP_CLK & 1u) {
    /* the mux changes only with the module off */
    PRU_CM_PER_ICSS_CLKCTRL &= ~3u;
    if (wait_bits(&PRU_CM_PER_ICSS_CLKCTRL, 3u << 16, 3u << 16)) return -PRU_E_CLKSEL;
    PRU_CLKSEL_ICSS_OCP_CLK = 0;
    if (PRU_CLKSEL_ICSS_OCP_CLK & 1u) return -PRU_E_CLKSEL;
  }
  PRU_CM_PER_ICSS_CLKSTCTRL = (PRU_CM_PER_ICSS_CLKSTCTRL & ~3u) | PRU_CLKTRCTRL_SW_WKUP;
  PRU_CM_PER_ICSS_CLKCTRL = (PRU_CM_PER_ICSS_CLKCTRL & ~3u) | PRU_MODULEMODE_ENABLE;
  PRU_RM_PER_RSTCTRL &= ~PRU_ICSS_LRST;
  /* nothing in the ICSS may be touched before this: an unclocked access aborts */
  if (wait_bits(&PRU_CM_PER_ICSS_CLKCTRL, 3u << 16, 0)) return -PRU_E_CLOCK;
  int e = halt(0);
  if (!e) e = halt(1);
  if (e) return e;
  PRU_CFG_SYSCFG &= ~PRU_SYSCFG_STANDBY_INIT;
  if (wait_bits(&PRU_CFG_SYSCFG, PRU_SYSCFG_SUB_MWAIT, 0)) return -PRU_E_MWAIT;
  e = run(0);
  return e ? e : run(1);
}

int pru_reload(int core) { return run(core ? 1 : 0); }

uint32_t pru_tsctr(void) { return PRU_ECAP_TSCTR; }

int pru_pps(struct pru_pps* p) { return pru_pps_read(dram0, p); }
int pru_tcxo(struct pru_tcxo* t) { return pru_tcxo_read(dram0, t); }
uint32_t pru_alive(int core) { return (core ? dram1 : dram0)[P0_ALIVE / 4]; }

uint32_t pru_fire(uint32_t target, uint32_t addr, uint32_t value, int readback) {
  return pru_mbox_send(dram1, P1_OP_FIRE, target, addr, value,
                       readback ? 1u << P1_FL_READBACK_BIT : 0);
}
uint32_t pru_bridge(void) { return pru_mbox_send(dram1, P1_OP_BRIDGE, 0, 0, 0, 0); }
uint32_t pru_ping(void) { return pru_mbox_send(dram1, P1_OP_PING, 0, 0, 0, 0); }
int pru_poll(uint32_t seq, struct pru_res* r) { return pru_mbox_poll(dram1, seq, r); }
void pru_abort(uint32_t seq) { pru_mbox_abort(dram1, seq); }
