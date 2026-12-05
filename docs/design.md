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

The fit is a line and the bend the line leaves in its residuals, and the served time
runs on from the newest pulse along the curve's tangent. A line alone trails a crystal
whose rate is moving, by the drift times 85 s squared: 8.5 ns for each tenth of a part
in 1e9 per second, which a board warming or cooling reaches easily.

The receiver can put an edge only on its own 48 MHz clock, up to 10 ns from the second
it marks, and that error can sit on one side for minutes. UBX-TIM-TP says before each
pulse how far off its edge will be. `tb.c` pairs the message with its pulse by time of
week and the fit takes the pulse where it should have been. A pulse without its message
is used as it came.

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

One board, a NEO-M8N, a 100 Mb link through unmanaged switches. Where a figure is from
"the long run", that is 15 hours in service at 21 to 24 °C, answering 175,000 requests.

- **Pulse fit:** over the long run 1.2 to 9.0 ns RMS residual, 2.9 ns in the middle,
  with every pulse taken where the receiver says it should have been: 34 of 53,900
  pulses came without that word, and none was rejected. Without it, 7 to 20 ns.
- **Timed write:** PRU1's write lands 153 to 162 ns after its target, with no outlier
  in 1,218 samples.
- **Basic replies:** the transmission starts within 2 to 3 ns RMS of the time written
  in the reply. Over the long run all 16,800 primed replies started on their grid
  point, and no request went unanswered for want of a stamp.
- **Served time:** over the long run three other GPS clocks with hardware time stamps
  each asked once a second in interleaved mode:

  | Observer | Mean | Scatter of one-minute means | 95% of minutes within | Range |
  |---|---|---|---|---|
  | Intel i210, untagged network | −16 ns | 19 ns | 39 ns of the mean | −87 to +44 ns |
  | Intel i226, on the VLAN | +5 ns | 23 ns | 46 ns of the mean | −82 to +58 ns |
  | The [ESP32 clock](https://github.com/dniminenn/esp32-ntp), on the VLAN | −6 ns | 25 ns | 48 ns of the mean | −90 to +69 ns |

  Each clock has its own GPS receiver. The other three agree with each other better
  than with this board: 11 to 15 ns of scatter between them. Hour by hour the first
  observer's scatter ran from 6 to 26 ns, 11 ns in the middle. The same observer in
  basic mode read −16 ns with 20 ns of scatter, −94 to +57 ns.
- **Excursions:** twice in the long run, for 35 and 45 minutes, the board sat about
  40 ns behind its own mean, the first observer's reading reaching −87 ns, and all
  three observers saw it at once. The pulse fit, the path delay and the bridge between the two counters did not
  move, and the count of satellites in use fell during the first. That points at the
  receiver's time solution, but the cause is not established. Outside those minutes
  the three scatters are 16, 19 and 21 ns.
- **Stability:** the error does not build up. The Allan deviation of the first
  observer's minute means, the observer's own noise included, falls from 1.1e-10 at
  one minute to 2.4e-11 at 16 minutes, 1.0e-11 at one hour and 2.5e-12 at four hours.
- **What the fit and the edge message bought:** over half an hour before them the
  first observer saw 15 ns of scatter over a range of 72 ns, and over the half hour
  after, 7 ns over 34 ns.
- **As an observer:** over the long run the board read the same three clocks at
  +14, −23 and +5 ns with 19, 24 and 24 ns of scatter, the first the mirror image of
  what that clock read of the board.
- **Holdover:** 200 s without pulses, through a retune the table had not seen: +95 to
  −300 ns against another GPS clock, locked again within 10 s.

## Not done

- The calibration is one number from one network. How it divides between receive and
  transmit is not known, so the round-trip delay a client computes is off by a constant.
- PTP is untagged only. Each network has one static IPv4 address.
- Holdover has not been run for longer than 200 s.
- The cause of the excursions in served time is not established.

[Hardware](hardware.md) | [Operation](operation.md) | [README](../README.md)
