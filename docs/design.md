# Design

The board runs one image and no operating system: [`fw/`](../fw/) on the ARM core,
which loads the two PRU programs in [`pru/`](../pru/). The wiring is in
[Hardware](hardware.md); booting, building and metrics are in [Operation](operation.md).

## What runs where

| Part | Job |
|------|-----|
| **ARM core** | One polled loop, MMU off, no interrupts. Ethernet driver, NTP server, PTP grandmaster, statistics and commands, the clock fit, the holdover model. |
| **CPTS** | The Ethernet switch's time stamp unit, 250 MHz. It is told that IPv4 is its time sync ethertype, so it stamps every IPv4 frame without options in both directions at 4 ns. |
| **PRU0** | The GPS pulse is latched by the eCAP unit in silicon against a 200 MHz counter. PRU0 copies the capture out and counts the DS3231's 32.768 kHz edges on the same counter. |
| **PRU1** | Writes a register at a chosen count of that counter. This starts a transmission, or pushes a CPTS event that ties the two counters together. |

The transmit frame is kept in on-chip RAM. In external RAM a memory refresh could
hold the MAC's read of the frame and start it late.

## Time

The receiver's messages name each second and PRU0 captures its pulse. `clock.c` fits
the last 32 pulses, so any count of the 200 MHz counter reads as time. A constant
between that counter and the CPTS counter, measured once a second, does the same for
packet stamps.

The receiver is listened to at 115200 baud. If it sends nothing recognisable there
for five seconds the firmware tries 9600, the speed of a receiver that lost its
settings, and goes back and forth until it hears messages. If messages arrive without
UBX-NAV-PVT it asks for that message.

## NTP

A request's receive time is its CPTS stamp moved to the end of the frame, where
NTP receive times are taken: chrony does the same with its hardware stamps. A reply's
transmit time has to be in the reply before it leaves, so the firmware decides when it
will leave and then makes that happen: PRU1 starts the transmission at a chosen count.

The MAC starts a frame on an 80 ns grid kept by the PHY's clock. A frame the switch
does not forward is sent 200 µs ahead of a basic reply to show where the grid is. The
reply is then placed to be ready half way between two grid points, and the transmit
time written into it is the predicted start. The CPTS stamp of the reply checks every
prediction.

Interleaved mode is served too: the reply carries the stamped transmit time of the
previous reply to that client.

With `CFG_VLAN` set the board has a second address on that tagged VLAN. It answers
ARP, ping and NTP there; statistics and commands stay on the untagged network. Tagged
frames are stamped like untagged ones. Replies on the VLAN have their own transmit
timing, because a tagged frame is four bytes longer.

`CAL_RX_NS` and `CAL_TX_NS` are the fixed delays between the wire and the stamps. Only
their difference shows in served time. It was set so that two GPS clocks with hardware
time stamps on gigabit ports, one on each network, read this board at zero: uncalibrated,
both read it 0.5 µs ahead. The figure includes whatever asymmetry the path between a
100 Mb port and a gigabit observer has, so another network needs its own value.

## Measuring other servers

With `CFG_PROBES` set the board is also an NTP client of up to four servers. It sends
each one request a second, stamps both ends of the exchange with the CPTS and scores it
against its own clock, in interleaved mode when the server offers it. Nothing it
measures steers the clock, and while it has no GPS it asks nothing.

Statistics page `o` holds the last exchanges of each server, one line for each second,
so a collector that misses a few polls loses nothing.

## PTP

With `CFG_PTP_DOMAIN` set to a domain number the board is a two-step grandmaster:
Sync and Follow_Up once a second, Announce every two seconds, Delay_Resp on request.
The default is off.

Separately, the firmware can measure its stamps against another grandmaster without
following it (`CFG_MEAS_DOMAIN`, `CFG_MEAS_GM`).

## Holdover

The DS3231's 32 kHz output is counted against the GPS-fitted clock. Its oscillator is
retuned in steps as its temperature changes, so its error is a sawtooth. `tcxo.c`
learns, for every quarter degree, the error at the warm edge and at the cold edge of
that step. It is the model of the
[ESP32 clock](https://github.com/dniminenn/esp32-ntp), ported with its tests.

When the pulses stop, the clock runs on the DS3231 through that model, and the root
dispersion in every reply grows with the time spent without GPS.

The learned table is saved in the EEPROM on the DS3231 module: two copies written in
turn, each checked by reading it back, once an hour when enough was learned. It is
loaded at start.

## Measured

One board, a NEO-M8N, a 100 Mb link through unmanaged switches.

- **Pulse fit:** 7 to 20 ns RMS residual.
- **Timed write:** PRU1's write lands 153 to 162 ns after its target, with no outlier
  in 1,218 samples.
- **Basic replies:** the transmission starts within 2 to 3 ns RMS of the time written
  in the reply. In the last runs every primed reply started on its grid point.
- **Served time:** two GPS clocks with hardware time stamps, one on the untagged
  network and one on the VLAN, read the calibrated board within 45 ns of themselves
  over half an hour: the one-minute means wander between +30 and −45 ns, by tens of
  nanoseconds over minutes, with no restart or link change in between. They read each
  other within 27 ns. Each clock has its own GPS receiver; which of them moves is not
  established.
- **As an observer:** half an hour into a run the board read three other GPS clocks
  at +37 to +42 ns, the mirror image of what they read of it at that moment.
- **Holdover:** 200 s without pulses, through a retune the table had not seen: +95 to
  −300 ns against another GPS clock, locked again within 10 s.

## Not done

- The calibration is one number from one network. How it divides between receive and
  transmit is not known, so the round-trip delay a client computes is off by a constant.
- PTP is untagged only. Each network has one static IPv4 address.
- No run longer than a few minutes has been analysed yet, for accuracy or for holdover.

[Hardware](hardware.md) | [Operation](operation.md) | [README](../README.md)
