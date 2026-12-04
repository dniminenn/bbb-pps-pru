# Hardware

- **Board:** BeagleBone Black (AM335x), booting from its SD card.
- **GPS receiver** with a PPS output and a UART. Used here: u-blox NEO-M8N at 115200
  baud. The firmware reads UBX-NAV-PVT or NMEA RMC, and asks a u-blox receiver for
  UBX-NAV-PVT if it is not sending it.
- **DS3231 module on I2C2**, doing four jobs:
  - its 32.768 kHz output is the holdover oscillator, counted by PRU0
  - its die temperature drives the holdover model
  - its clock is set from GPS
  - the EEPROM on the module (2 KB at 0x50 to 0x57) keeps the learned table
- **Ethernet:** the on-chip switch and its PHY, 100 Mb.

## Pinout

| Pin | Offset | Mode | Signal |
|------|--------|------|--------|
| **P8_15** | 0x3c | 5, `ecap0_capin` | GPS PPS into eCAP CAP1 |
| **P9_41A** | 0x1b4 | 5, `pru0_r31_16` | DS3231 32.768 kHz |
| **P9_41B** | 0x1a8 | 7, gpio in | parked companion pad |
| P9_11/13 | | UART4 RX/TX | GPS serial |
| P9_19/20 | | I2C2 | DS3231 and its EEPROM |

P8_15 and P9_41A carry input-enable and pull-up. The 32 kHz output is open drain:
the internal pull-up carries it, and PRU0 counts the falling edges the RTC drives
hard, so the slow pulled rise never matters. P9_41B is the companion pad of the same
header pin, muxed to a plain input so it cannot contend.

The firmware sets these pads itself. No device tree or overlay is involved.

[Design](design.md) | [Operation](operation.md) | [README](../README.md)
