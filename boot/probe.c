/*
 * Bare-metal probe for the bareboot chain. Results go to AM335x RTC scratch registers,
 * which survive warm and watchdog resets; SCRATCH2 belongs to U-Boot's bootcount.
 *
 * SCRATCH0: [31:24]=0xBA [23:20]=stage [19:16]=exception [15:8]=U-Boot id [7:0]=PRM_RSTST
 * SCRATCH1: [31]=WDT1 clocked [30]=WDT1 counting [29:24]=WCLR [23:16]=WSPR[7:0] [15:0]=WLDR[31:16]
 */
#include <stdint.h>
#include "bb.h"

#define R32(a) (*(volatile uint32_t *)(uintptr_t)(a))
#define R8(a)  (*(volatile uint8_t *)(uintptr_t)(a))

enum {
    ST_ENTERED = 1,
    ST_PROBED = 2,
    ST_RESETTING = 3,
    ST_HANG_UBOOT_WDT = 4,
    ST_HANG_OWN_WDT = 5,
    ST_HANG_NO_WDT = 6,
};

void bb_main(void);

static uint32_t uboot_id, rstst;

static void rtc_unlock(void)
{
    R32(RTC_BASE + RTC_KICK0) = RTC_KICK0_KEY;
    R32(RTC_BASE + RTC_KICK1) = RTC_KICK1_KEY;
}

static void record(uint32_t stage)
{
    R32(RTC_BASE + RTC_SCRATCH0) = ((uint32_t)BB_TAG << 24) | ((stage & 0xf) << 20) |
                                   ((uboot_id & 0xff) << 8) | (rstst & 0xff);
    __asm__ volatile("dsb" ::: "memory");
}

static int wdt_clocked(void)
{
    return (R32(CM_WKUP_WDT1_CLKCTRL) & 0x30003) == 0x2;
}

__attribute__((unused)) static int wdt_wait(uint32_t mask)
{
    for (uint32_t i = 0; i < 4000000; i++)
        if (!(R32(WDT1_BASE + WDT_WWPS) & mask))
            return 1;
    return 0;
}

static int wdt_counting(void)
{
    uint32_t c0 = R32(WDT1_BASE + WDT_WCRR);
    for (uint32_t i = 0; i < 2000000; i++)
        if (R32(WDT1_BASE + WDT_WCRR) != c0)
            return 1;
    return 0;
}

static uint32_t probe_wdt(int *counting)
{
    *counting = 0;
    if (!wdt_clocked())
        return 0;
    uint32_t wspr = R32(WDT1_BASE + WDT_WSPR);
    uint32_t wclr = R32(WDT1_BASE + WDT_WCLR);
    uint32_t wldr = R32(WDT1_BASE + WDT_WLDR);
    *counting = wdt_counting();
    return (1u << 31) | ((uint32_t)*counting << 30) | ((wclr & 0x3f) << 24) |
           ((wspr & 0xff) << 16) | (wldr >> 16);
}

static uint32_t find_uboot(void)
{
    static const char pat[] = "U-Boot 20";
    for (uint32_t a = 0x9F000000; a < 0x9FFFFFF0; a++) {
        uint32_t i = 0;
        while (i < sizeof(pat) - 1 && R8(a + i) == (uint8_t)pat[i])
            i++;
        if (i != sizeof(pat) - 1)
            continue;
        uint8_t y0 = R8(a + 9), y1 = R8(a + 10);
        if (y0 >= '0' && y0 <= '9' && y1 >= '0' && y1 <= '9')
            return (uint32_t)((y0 - '0') << 4 | (y1 - '0'));
    }
    return 0xff;
}

#if BB_IMAGE_KIND == BB_KIND_HANG
static void wdt_kick(void)
{
    wdt_wait(1u << 3);
    R32(WDT1_BASE + WDT_WTGR) = R32(WDT1_BASE + WDT_WTGR) + 1;
    wdt_wait(1u << 3);
}

static int wdt_arm_60s(void)
{
    R32(CM_WKUP_WDT1_CLKCTRL) = 2;
    for (uint32_t i = 0; i < 4000000 && !wdt_clocked(); i++)
        ;
    if (!wdt_clocked())
        return 0;
    R32(WDT1_BASE + WDT_WSPR) = 0xAAAA;
    wdt_wait(1u << 4);
    R32(WDT1_BASE + WDT_WSPR) = 0x5555;
    wdt_wait(1u << 4);
    R32(WDT1_BASE + WDT_WCLR) = 0x20;
    wdt_wait(1u << 0);
    R32(WDT1_BASE + WDT_WLDR) = 0xFFE20000;
    wdt_wait(1u << 2);
    wdt_kick();
    R32(WDT1_BASE + WDT_WSPR) = 0xBBBB;
    wdt_wait(1u << 4);
    R32(WDT1_BASE + WDT_WSPR) = 0x4444;
    wdt_wait(1u << 4);
    return wdt_counting();
}
#endif

void bb_main(void)
{
    int counting;

    rtc_unlock();
    record(ST_ENTERED);
    rstst = R32(PRM_RSTST);
    R32(RTC_BASE + RTC_SCRATCH1) = probe_wdt(&counting);
    uboot_id = find_uboot();
    R32(PRM_RSTST) = rstst;
    record(ST_PROBED);

#if BB_IMAGE_KIND == BB_KIND_HANG
    if (counting) {
        wdt_kick();
        record(ST_HANG_UBOOT_WDT);
    } else if (wdt_arm_60s()) {
        record(ST_HANG_OWN_WDT);
    } else {
        record(ST_HANG_NO_WDT);
    }
    for (;;)
        __asm__ volatile("" ::: "memory");
#else
    record(ST_RESETTING);
#endif
}
