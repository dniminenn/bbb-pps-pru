// SPDX-License-Identifier: MIT-0
#include "ubx.h"
#include "nmea.h"

#define NAV_PVT_LEN 92
/* payload offsets (u-blox 8 / M8 protocol specification, UBX-NAV-PVT) */
enum { PVT_YEAR = 4, PVT_MONTH = 6, PVT_DAY = 7, PVT_HOUR = 8, PVT_MIN = 9, PVT_SEC = 10,
       PVT_VALID = 11, PVT_FIX = 20, PVT_FLAGS = 21, PVT_NUMSV = 23 };
#define VALID_ALL 0x07 /* validDate, validTime, fullyResolved */
#define FLAG_FIX_OK 0x01

static uint8_t buf[NAV_PVT_LEN];
static uint32_t pos, len;
static uint8_t cls, id, ca, cb;
static int wanted;
uint8_t ubx_fix, ubx_sats;

/* UBX-CFG-MSG: NAV-PVT once per solution on the port it arrives at */
const uint8_t ubx_want_pvt[UBX_WANT_PVT_LEN] = {0xB5, 0x62, 0x06, 0x01, 0x03, 0x00, 0x01, 0x07, 0x01, 0x13, 0x51};

static int pvt(uint32_t* ntp_sec) {
  ubx_fix = buf[PVT_FIX];
  ubx_sats = buf[PVT_NUMSV];
  if ((buf[PVT_VALID] & VALID_ALL) != VALID_ALL || !(buf[PVT_FLAGS] & FLAG_FIX_OK)) return 0;
  int y = buf[PVT_YEAR] | buf[PVT_YEAR + 1] << 8;
  int mo = buf[PVT_MONTH], d = buf[PVT_DAY], h = buf[PVT_HOUR], mi = buf[PVT_MIN], s = buf[PVT_SEC];
  if (y < 2020 || mo < 1 || mo > 12 || d < 1 || d > 31 || h > 23 || mi > 59 || s > 60) return 0;
  *ntp_sec = civil_to_ntp(y, mo, d, h, mi, s);
  return 1;
}

/* pos: 0, 1 sync; 2, 3 class and id; 4, 5 length; then payload; then two sums */
int ubx_feed(uint8_t c, uint32_t* ntp_sec) {
  if (pos == 0) { if (c == 0xB5) pos = 1; return 0; }
  if (pos == 1) { pos = c == 0x62 ? 2 : c == 0xB5 ? 1 : 0; ca = cb = 0; return 0; }
  if (pos >= 6 + len) {
    if (pos == 6 + len) {
      if (c != ca) { pos = 0; return 0; }
      pos++;
      return 0;
    }
    pos = 0;
    return c == cb && wanted && pvt(ntp_sec);
  }
  ca = (uint8_t)(ca + c);
  cb = (uint8_t)(cb + ca);
  if (pos == 2) cls = c;
  else if (pos == 3) id = c;
  else if (pos == 4) len = c;
  else if (pos == 5) {
    len |= (uint32_t)c << 8;
    wanted = cls == 0x01 && id == 0x07 && len == NAV_PVT_LEN;
    if (len > 4096) { pos = 0; return 0; } /* not a length any message has */
  } else if (wanted) {
    buf[pos - 6] = c;
  }
  pos++;
  return 0;
}
