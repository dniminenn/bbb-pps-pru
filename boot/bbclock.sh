#!/usr/bin/env bash
# The board as a clock that boots the bare image every time.
# usage: bbclock.sh update    from the firmware: through Linux, install the image, back into it
#        bbclock.sh install   from Linux: put the image and the hook in place, reboot into it
#        bbclock.sh linux     from the firmware: warm reset into Linux, once
#        bbclock.sh remove    from Linux: take the hook away, the board boots Linux again
#        bbclock.sh mark S0   from Linux: leave a word in RTC SCRATCH0 (tests the hook)
set -uo pipefail
HOST=${BB_HOST:?set BB_HOST to user@address of the board}
BIP=${HOST#*@}
HERE=$(cd "$(dirname "$0")" && pwd)
FW=${BB_FW:-$HERE/../fw/build/fw.bin}
ssh_b() { ssh -o BatchMode=yes -o LogLevel=ERROR -o ConnectTimeout=5 "$HOST" "$@"; }
say() { printf '%s %s\n' "$(date -u +%H:%M:%S)" "$*"; }
die() { say "STOP: $*"; exit 2; }
wait_fw() { local i; for i in $(seq 1 "${1:-120}"); do "$HERE/../tools/bbudp.py" "$BIP" stats 1 >/dev/null 2>&1 && return 0; sleep 1; done; return 1; }
wait_ssh() { local i; for i in $(seq 1 "${1:-300}"); do ssh_b true 2>/dev/null && return 0; sleep 2; done; return 1; }
wait_ssh_gone() { local i; for i in $(seq 1 60); do ssh_b true 2>/dev/null || return 0; sleep 1; done; return 1; }

case "${1:-}" in
update)
    "$0" linux && "$0" install ;;
install)
    ssh_b true || die "Linux does not answer; use 'bbclock.sh linux' first"
    scp -q -o BatchMode=yes "$FW" "$HOST:/dev/shm/bb-image.bin" || die "copy failed"
    scp -q -o BatchMode=yes "$HERE/hook/uEnv-clock.txt" "$HOST:/dev/shm/bb-uEnv.txt" || die "copy failed"
    ssh_b "cp /dev/shm/bb-image.bin /boot/firmware/bareboot.new && cp /dev/shm/bb-uEnv.txt /boot/firmware/uEnv.new && sync \
        && cmp /dev/shm/bb-image.bin /boot/firmware/bareboot.new && cmp /dev/shm/bb-uEnv.txt /boot/firmware/uEnv.new \
        && mv /boot/firmware/bareboot.new /boot/firmware/bareboot.bin && mv /boot/firmware/uEnv.new /boot/firmware/uEnv.txt && sync \
        && sha256sum /boot/firmware/bareboot.bin /boot/firmware/uEnv.txt" || die "install failed"
    say "rebooting into the image"
    ssh_b "sudo -n systemctl reboot" >/dev/null 2>&1
    wait_fw 120 || die "the firmware does not answer; Linux should return by itself"
    say "firmware answers"; "$HERE/../tools/bbudp.py" "$BIP" stats 2 | grep -a "^version\|^up_s\|^prev0\|^reset" ;;
linux)
    "$HERE/../tools/bbudp.py" "$BIP" linux 2 || die "the firmware does not answer"
    wait_ssh 300 || die "Linux did not come back"
    say "Linux answers"; ssh_b "tr ' ' '\n' < /proc/cmdline | grep '^bareboot\.'" ;;
remove)
    ssh_b "rm -f /boot/firmware/uEnv.txt && sync && test ! -e /boot/firmware/uEnv.txt" || die "could not remove the hook"
    say "hook removed" ;;
mark)
    scp -q -o BatchMode=yes "$HERE/bbctl.py" "$HOST:/dev/shm/bbctl.py" || die "copy failed"
    ssh_b "sudo -n python3 /dev/shm/bbctl.py mark $2 0" || die "mark failed" ;;
*)
    echo "usage: bbclock.sh update|install|linux|remove|mark S0HEX" >&2; exit 1 ;;
esac
