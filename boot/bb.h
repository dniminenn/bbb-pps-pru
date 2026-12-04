#ifndef BB_H
#define BB_H

#define RTC_BASE        0x44E3E000
#define RTC_SCRATCH0    0x60
#define RTC_SCRATCH1    0x64
#define RTC_SCRATCH2    0x68
#define RTC_KICK0       0x6C
#define RTC_KICK1       0x70
#define RTC_KICK0_KEY   0x83E70B13
#define RTC_KICK1_KEY   0x95A4F1E0

#define PRM_RSTCTRL     0x44E00F00
#define PRM_RSTST       0x44E00F08
#define CM_WKUP_WDT1_CLKCTRL 0x44E004D4

#define WDT1_BASE       0x44E35000
#define WDT_WCLR        0x24
#define WDT_WCRR        0x28
#define WDT_WLDR        0x2C
#define WDT_WTGR        0x30
#define WDT_WWPS        0x34
#define WDT_WSPR        0x48

#define BB_IMAGE_MAGIC  0x31544242      /* "BBT1" */
#define BB_TAG          0xBA

#define BB_KIND_PROBE   1
#define BB_KIND_HANG    2

#ifndef BB_IMAGE_KIND
#define BB_IMAGE_KIND   BB_KIND_PROBE
#endif

#endif
