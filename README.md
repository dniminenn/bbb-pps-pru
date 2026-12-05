# PRU PPS: a bare-metal GPS Stratum 1 clock on the BeagleBone Black

A BeagleBone Black, a GPS module with a PPS output and a DS3231, serving time with
**no operating system**. One bare-metal image on the ARM core and both PRU cores of the
AM335x makes the board a **Stratum 1 NTP server** and a **PTP grandmaster**, with time
stamps and transmit starts taken in hardware:

- **PRU0** owns the reference. The GPS pulse-per-second edge is latched **in silicon**
  by the ICSS eCAP capture unit against a free-running 200 MHz counter. The same core
  counts the 32.768 kHz output of a DS3231 TCXO, the holdover oscillator.
- **PRU1** starts transmissions. It writes the register that hands a frame to the MAC
  at a chosen count of that counter, so a reply leaves when its own transmit time says
  it does.
- **The Ethernet switch's time stamp unit** stamps every IPv4 frame, received and
  sent, at 4 ns.
- **The ARM core** runs one polled loop with no interrupts: the Ethernet driver, NTP
  (basic and interleaved), PTP, the clock fit, the DS3231 holdover model, and
  statistics over UDP.

It boots from the unchanged U-Boot on the SD card. If an image fails, the board falls
back to the Linux install on the same card.

## Measured

One board, a NEO-M8N, 100 Mb through unmanaged switches, 15 hours in service:

- **Pulse fit:** 1.2 to 9.0 ns RMS residual of the GPS pulses against the fitted clock,
  2.9 ns in the middle, each pulse taken where the receiver's UBX-TIM-TP says it should
  have been.
- **Transmit timing:** a basic NTP reply starts onto the wire within 2 to 3 ns RMS of
  the transmit time written in it.
- **Served time:** three other GPS clocks with hardware time stamps read the calibrated
  board at −16, +5 and −6 ns, their one-minute means scattered by 19, 23 and 25 ns and
  never further out than −90 to +69 ns. Twice, for 35 and 45 minutes, the board sat about
  40 ns behind its own mean; the cause is not established.
- **Holdover:** 200 s without GPS pulses, through a DS3231 retune it had not learned,
  stayed within +95 to -300 ns of another GPS clock.

The full figures are in [Design](docs/design.md#measured).
What is not done yet is listed at the end of [Design](docs/design.md#not-done).

## Quick start

```bash
cd fw
cp config.local.h.example config.local.h   # the board's address and a command token
make && make test
BB_HOST=debian@192.168.1.123 ../boot/bbclock.sh install   # the board, running Linux
```

`boot/bbclock.sh linux` brings Linux back for one boot.

## Documentation

1. **[Hardware](docs/hardware.md)**: the board, the receiver, the DS3231, pinout
2. **[Design](docs/design.md)**: what runs where, time, NTP, PTP, holdover, measurements
3. **[Operation](docs/operation.md)**: boot and fallback, build and install, statistics, commands, metrics

## Source Code

- [`fw/`](fw/): the image for the ARM core, with host tests
- [`pru/`](pru/): the two PRU programs, their loader, and a cycle-by-cycle simulator for tests
- [`boot/`](boot/): the U-Boot hook, the install script, and the probe images used to prove the boot path
- [`exporter/`](exporter/): the Prometheus exporter and the Grafana dashboard generator
- [`tools/`](tools/): the statistics client and the analysis scripts

## The Linux system

This project began as a Linux system: Debian with an RT kernel, chrony, kernel modules
that expose the PRU captures as a PTP hardware clock, and PRU1 stamping every frame.
It is on the [`legacy`](https://github.com/dniminenn/bbb-pps-pru/tree/legacy) branch,
with its documentation and the
[writeup](https://dnim.dev/blog/bbb-pru-pps-timestamping).
