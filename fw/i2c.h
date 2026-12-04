// SPDX-License-Identifier: MIT-0
// I2C2 master (P9_19 SCL, P9_20 SDA), 100 kHz, polled. A call starts a
// transfer and i2c_poll() moves it on; nothing here waits for the bus.
#pragma once
#include <stdint.h>

#define I2C_MAX 16 /* data bytes in one transfer, besides the register */

enum {
  I2C_E_BUSY = 1, /* the bus never went free */
  I2C_E_TIMEOUT,  /* a transfer stopped moving: the module was reset */
  I2C_E_NACK,     /* no acknowledge: device absent or refused a byte */
  I2C_E_LOST,     /* arbitration lost */
};

/* Pads, module clock, reset, 100 kHz. 0, or a negative step number. */
int i2c_init(void);
/* Starts writing n bytes (copied) to register `reg` of device `dev`.
 * 0, or -1 when not ready or a transfer is under way. */
int i2c_write(uint8_t dev, uint8_t reg, const uint8_t* p, int n);
/* Starts writing `reg`, then a repeated start and n bytes read into p,
 * which must stay valid until the transfer ends. 0 or -1 as i2c_write. */
int i2c_read(uint8_t dev, uint8_t reg, uint8_t* p, int n);
/* Every pass of the main loop. 1 once when a transfer has ended well,
 * -I2C_E_* once when it failed, else 0. */
int i2c_poll(void);
int i2c_busy(void);
