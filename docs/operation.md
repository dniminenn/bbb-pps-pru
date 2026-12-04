# Operation

## Boot

U-Boot on the SD card is unchanged. Its `uEnv.txt` ([`hook/uEnv-clock.txt`](../boot/hook/uEnv-clock.txt))
loads `/bareboot.bin` from the first partition and jumps to it. The Linux install on
the same card stays as it was and is the fallback. It is the system on the
[`legacy`](https://github.com/dniminenn/bbb-pps-pru/tree/legacy) branch.

The hook and the image talk through a register that survives a warm reset, RTC
SCRATCH0:

| The hook finds | It boots |
|----------------|----------|
| nothing (power on) | the image |
| a mark of a run that had been spoken to | the image |
| a mark of a run that ended before anyone spoke to it | Linux |
| its own mark, which the image replaces as soon as it runs | Linux |
| a request for Linux | Linux, once |

So a broken image costs one failed boot and leaves the board on Linux, where `ssh`
works. The values that led there are on the kernel command line as `bareboot.s0` and
`bareboot.s1`.

The image arms the watchdog. It resets itself when no frame arrived for ten minutes,
or nobody spoke to it for an hour. A run that was never spoken to resets after fifteen
minutes: to Linux if it had a link, to the image again if the network never came up.

## Build and install

clang, lld and the LLVM binutils build the image. `pasm`, TI's PRU assembler, is
fetched and built at a pinned commit.

```bash
cd fw
cp config.local.h.example config.local.h   # address, command token, optional VLAN
make            # build/fw.bin
make test       # host tests
make -C ../pru test
```

With the board running Linux:

```bash
BB_HOST=debian@192.168.1.123 boot/bbclock.sh install
```

It copies the image and the hook to the first partition and reboots into the image.

A board that runs the image is updated over the network with `bbclock.sh update`: the
image is asked for one boot of Linux, the new image is installed from there, and the
board reboots into it. That takes about two minutes. If the new image does not come
up, the board is back on Linux and the same command installs another.

`bbclock.sh linux` brings Linux back once; the next reboot starts the image again.
`bbclock.sh remove` takes the hook away.

## Settings

Settings are in [`fw/config.h`](../fw/config.h); change them and rebuild.

- `CFG_IP`, `CFG_MAC`, `CFG_CMD_TOKEN`: the board's address and the token its commands
  need. Define them in `fw/config.local.h`, which git ignores, to keep a board's own
  values out of the repository. Replies go back to the Ethernet address a request came
  from, so there is no netmask or gateway to set.
- `CFG_VLAN`, `CFG_VLAN_IP`: a second address on a tagged VLAN, for time only.
- `CFG_PROBES`: up to four NTP servers to measure against this clock, each with
  whether it is on the VLAN.
- `CFG_PTP_DOMAIN`: the PTP domain to serve in, or -1 for no PTP. `PTP_UTC_OFFSET` is TAI
  minus UTC and has to follow leap seconds by hand.
- `CFG_MEAS_DOMAIN`, `CFG_MEAS_GM`: the grandmaster the stamps are measured against.
- `CAL_RX_NS`, `CAL_TX_NS`: latency between the wire and the time stamps. They were
  calibrated against two observers on one network; another switch or cable needs its
  own. The `C` command below sets them in the running image, to try a value against
  an observer before it goes in `config.h`.

## Statistics and commands

UDP port 9123. A one-letter datagram is answered with a page of `key value` lines:

| Letter | Page |
|--------|------|
| `s` | board, link, frame counters, last reset |
| `c` | time stamp unit |
| `g` | receiver, pulses, clock fit |
| `h` | holdover, DS3231, table store |
| `n` | NTP, PTP, transmit grid |
| `q` | PRUs, timed sends |
| `o` | other servers as measured from here |

Commands carry the token from `config.local.h`:

| Datagram | Effect |
|----------|--------|
| `R <token>` | warm reset |
| `L <token>` | warm reset into Linux, once |
| `S <token>` | save the learned table now |
| `H <token> <seconds>` | act as if the pulses stopped for that long |
| `W <token>` | stop feeding the watchdog |
| `C <token> <rx_ns> <tx_ns>` | set the calibration until the next reset |

[`tools/bbudp.py`](../tools/bbudp.py) sends them.

## Metrics

[`exporter/bbbclock_exporter.py`](../exporter/bbbclock_exporter.py) runs on
another machine. On each scrape it asks for the pages and serves every numeric key as
`bbbclock_<key>`, and the common ones under the names the ESP32 clock's exporter uses.
[`exporter/dashboard.py`](../exporter/dashboard.py) writes the Grafana dashboard:

```bash
python3 exporter/dashboard.py <datasource uid> <clock_host label> > clock.json
```

[Hardware](hardware.md) | [Design](design.md) | [README](../README.md)
