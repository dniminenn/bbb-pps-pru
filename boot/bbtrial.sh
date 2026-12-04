#!/usr/bin/env bash
# Host side of one bareboot trial: stage files, arm, reboot, wait, collect, neutralise.
# usage: bbtrial.sh precheck|r1|r2a|r2|r3|r4|r5|r6|fw|status|cleanup
set -uo pipefail

HOST=${BB_HOST:?set BB_HOST to user@address of the board}
HERE=$(cd "$(dirname "$0")" && pwd)
LOGDIR=${BB_LOGDIR:-$HERE/logs}
SERVICES="chrony pruts pru-pps-shm ptp4l"
RETURN_LIMIT=600
mkdir -p "$LOGDIR"
trial=${1:?usage: bbtrial.sh precheck|r1|r2a|r2|r3|r4|r5|r6|fw|status|cleanup}
LOG="$LOGDIR/$trial-$(date -u +%Y%m%dT%H%M%SZ).log"

ssh_b() { ssh -o BatchMode=yes -o LogLevel=ERROR -o ConnectTimeout=5 -o ServerAliveInterval=2 -o ServerAliveCountMax=3 "$HOST" "$@"; }
log() { printf '%s %s\n' "$(date -u +%H:%M:%S.%3N)" "$*" | tee -a "$LOG"; }
run() { log "\$ $*"; ssh_b "$@" 2>&1 | tee -a "$LOG"; return "${PIPESTATUS[0]}"; }
die() { log "STOP: $*"; exit 2; }

push_tools() {
    scp -q -o BatchMode=yes -o LogLevel=ERROR "$HERE/bbctl.py" "$HOST:/dev/shm/bbctl.py" || die "scp bbctl.py failed"
}

precheck() {
    push_tools
    run "systemctl is-active $SERVICES" || die "services not all active"
    run "sudo -n python3 /dev/shm/bbctl.py status" || die "bbctl status failed"
    ssh_b "sudo -n python3 /dev/shm/bbctl.py status" | grep -q ARMED && die "board is already armed"
    run "ls -la /boot/firmware/"
    ssh_b "test ! -e /boot/firmware/uEnv.txt" || die "/boot/firmware/uEnv.txt already present"
}

stage() {   # $1 hook file, $2 optional image
    scp -q -o BatchMode=yes -o LogLevel=ERROR "$HERE/hook/$1" "$HOST:/dev/shm/bb-uEnv.txt" || die "scp hook failed"
    if [ -n "${2:-}" ]; then
        local img="$2"; [ "${img#/}" = "$img" ] && img="$HERE/build/$img"
        scp -q -o BatchMode=yes -o LogLevel=ERROR "$img" "$HOST:/dev/shm/bb-image.bin" || die "scp image failed"
        run "cp /dev/shm/bb-image.bin /boot/firmware/bareboot.bin && sync && cmp /dev/shm/bb-image.bin /boot/firmware/bareboot.bin" || die "image copy failed"
    fi
    run "cp /dev/shm/bb-uEnv.txt /boot/firmware/uEnv.txt && sync && cmp /dev/shm/bb-uEnv.txt /boot/firmware/uEnv.txt && { sha256sum /boot/firmware/uEnv.txt /boot/firmware/bareboot.bin 2>/dev/null; true; }" || die "hook copy failed"
}

reboot_and_wait() {
    local t0 tdown="" tup="" now
    t0=$(date +%s.%N)
    log "reboot issued t0=$t0"
    ssh_b "sudo -n systemctl reboot" >>"$LOG" 2>&1
    while :; do
        now=$(date +%s.%N)
        if [ -z "$tdown" ]; then
            ssh_b true 2>/dev/null || { tdown=$now; log "ssh down after $(echo "$now - $t0" | bc) s"; }
        elif ssh_b true 2>/dev/null; then
            tup=$(date +%s.%N); log "ssh back after $(echo "$tup - $t0" | bc) s"; break
        fi
        if [ "$(echo "$now - $t0 > $RETURN_LIMIT" | bc)" = 1 ]; then
            log "board did not return within $RETURN_LIMIT s; armed state: $ARMED_DESC"
            die "no return; do not try anything else"
        fi
        sleep 2
    done
    T0=$t0; TUP=$tup
}

collect() {
    push_tools
    local i
    for i in $(seq 1 60); do ssh_b "systemctl is-active $SERVICES" >/dev/null 2>&1 && break; sleep 2; done
    run "systemctl is-active $SERVICES"
    run "awk '{print \$1}' /proc/uptime; date +%s.%N" | tail -2 > "$LOG.kt"
    local up wall
    up=$(sed -n 1p "$LOG.kt"); wall=$(sed -n 2p "$LOG.kt")
    log "kernel start (board clock) = $(echo "$wall - $up" | bc), i.e. $(echo "$wall - $up - $T0" | bc) s after reboot issued"
    rm -f "$LOG.kt"
    run "tr ' ' '\n' < /proc/cmdline | grep '^bareboot\.' || echo 'no bareboot.* on cmdline'"
    run "sudo -n python3 /dev/shm/bbctl.py status"
    run "ls -la /boot/firmware/; sha256sum /boot/firmware/uEnv.txt 2>/dev/null"
    run "sudo -n dmesg | grep -iE 'reset|watchdog|wdt' | head -5"
}

neutralise() {
    ssh_b "sudo -n python3 /dev/shm/bbctl.py status" | grep -q ARMED && run "sudo -n python3 /dev/shm/bbctl.py disarm"
    run "rm -f /boot/firmware/uEnv.txt && sync && test ! -e /boot/firmware/uEnv.txt && echo hook removed" || die "could not remove hook"
}

pps_wait() {
    local i t
    for i in $(seq 1 300); do
        ssh_b "chronyc -n tracking" 2>/dev/null | grep -q '^Reference ID.*(PPS)' && break
        sleep 2
    done
    t=$(date +%s.%N)
    run "chronyc -n tracking | head -6"
    ssh_b "chronyc -n tracking" | grep -q '^Reference ID.*(PPS)' || die "PPS not selected 600 s after services"
    log "PPS selected $(echo "$t - $TUP" | bc) s after ssh back, $(echo "$t - $T0" | bc) s after reboot issued"
}

BIP=${HOST#*@}
FW_LIMIT=900
udp() { "$HERE/../tools/bbudp.py" "$BIP" "$@"; }

reboot_to_fw() {   # sets T0, TFW
    local now tdown=""
    T0=$(date +%s.%N)
    log "reboot issued t0=$T0"
    ssh_b "sudo -n systemctl reboot" >>"$LOG" 2>&1
    while :; do
        now=$(date +%s.%N)
        if [ -z "$tdown" ]; then
            ssh_b true 2>/dev/null || { tdown=$now; log "ssh down after $(echo "$now - $T0" | bc) s"; }
        elif udp stats 1 >/dev/null 2>&1; then
            TFW=$(date +%s.%N); log "firmware answers on udp 9123 after $(echo "$TFW - $T0" | bc) s"; return 0
        elif ssh_b true 2>/dev/null; then
            TUP=$(date +%s.%N); log "Linux came back after $(echo "$TUP - $T0" | bc) s without the firmware answering"
            collect; neutralise; die "firmware never answered; status words above"
        fi
        if [ "$(echo "$now - $T0 > $FW_LIMIT" | bc)" = 1 ]; then
            log "neither firmware nor Linux within $FW_LIMIT s; armed state: $ARMED_DESC"
            die "no return; do not try anything else"
        fi
        sleep 1
    done
}

wait_linux() {   # $1 = reference time; sets TUP
    local now tfw_gone="" tlast=""
    while :; do
        now=$(date +%s.%N)
        if udp stats 0.2 >/dev/null 2>&1; then tlast=$now; sleep 0.2; else break; fi
        [ "$(echo "$now - $1 > 60" | bc)" = 1 ] && { log "firmware still answering 60 s after command"; break; }
    done
    [ -n "$tlast" ] && log "firmware last answered $(echo "$tlast - $1" | bc) s after command"
    while :; do
        now=$(date +%s.%N)
        if [ -z "$tfw_gone" ] && ! udp stats 0.5 >/dev/null 2>&1; then
            tfw_gone=$now; log "firmware stopped answering $(echo "$now - $1" | bc) s after command"
        fi
        if ssh_b true 2>/dev/null; then
            TUP=$(date +%s.%N)
            log "ssh back $(echo "$TUP - $1" | bc) s after command, $(echo "$TUP - $T0" | bc) s after reboot issued"
            return 0
        fi
        if [ "$(echo "$now - $T0 > $FW_LIMIT" | bc)" = 1 ]; then
            log "Linux not back within $FW_LIMIT s of reboot; armed state: $ARMED_DESC"
            die "no return; do not try anything else"
        fi
        sleep 1
    done
}

fw_checks() {   # $1 tag
    log "--- firmware checks ($1)"
    udp stats 2 > "$LOGDIR/$1-stats-first.txt" 2>&1; cat "$LOGDIR/$1-stats-first.txt" | tee -a "$LOG"
    log "\$ ping -c 3"; ping -c 3 -W 1 "$BIP" 2>&1 | tee -a "$LOG"
    log "\$ ip neigh"; ip neigh show "$BIP" 2>&1 | tee -a "$LOG"
    log "\$ udp wrong token"; udp denied 2 2>&1 | tee -a "$LOG"
    log "\$ ping -i 0.2 -c 300 (60 s)"; ping -i 0.2 -c 300 -W 1 "$BIP" > "$LOGDIR/$1-ping60.txt" 2>&1; tail -3 "$LOGDIR/$1-ping60.txt" | tee -a "$LOG"
    udp stats 2 > "$LOGDIR/$1-stats.txt" 2>&1; cat "$LOGDIR/$1-stats.txt" | tee -a "$LOG"
    [ "$1" = r5 ] || return 0
    log "\$ udp burst: 200 at 5 ms, then 50 back-to-back"; udp burst 2>&1 | tee -a "$LOG"
    udp stats 2 > "$LOGDIR/$1-stats-burst.txt" 2>&1; cat "$LOGDIR/$1-stats-burst.txt" | tee -a "$LOG"
    log "idle 200 s, no traffic from harold"; sleep 200
    udp stats 2 > "$LOGDIR/$1-stats-idle.txt" 2>&1; cat "$LOGDIR/$1-stats-idle.txt" | tee -a "$LOG"
    log "\$ ping -c 5 after idle"; ping -c 5 -W 1 "$BIP" 2>&1 | tail -2 | tee -a "$LOG"
}

arm() {
    ARMED_DESC="$1"
    run "sudo -n python3 /dev/shm/bbctl.py arm" || die "arm failed"
}

ARMED_DESC="nothing"
case "$trial" in
precheck|status)
    precheck ;;
r1)
    precheck
    run "sudo -n python3 /dev/shm/bbctl.py mark 0b5e0f01 5a5a1234" || die "mark failed"
    run "sudo -n python3 /dev/shm/bbctl.py status"
    ARMED_DESC="no hook; RTC scratch0/1 marked 0b5e0f01/5a5a1234"
    reboot_and_wait; collect; pps_wait ;;
r2a)
    precheck; stage uEnv-report.txt
    ARMED_DESC="hook uEnv-report.txt present, NOT armed"
    reboot_and_wait; collect; neutralise; pps_wait ;;
r2)
    precheck; stage uEnv-report.txt
    arm "hook uEnv-report.txt (no image), scratch0 armed"
    reboot_and_wait; collect; neutralise; pps_wait ;;
r3)
    precheck; stage uEnv-image.txt bareboot-probe.bin
    arm "hook uEnv-image.txt + bareboot-probe.bin (records, warm-resets), scratch0 armed"
    reboot_and_wait; collect; neutralise; pps_wait ;;
r4)
    precheck; stage uEnv-image.txt bareboot-hang.bin
    arm "hook uEnv-image.txt + bareboot-hang.bin (records, hangs for WDT1), scratch0 armed"
    reboot_and_wait; collect; neutralise; pps_wait ;;
r5|r6)
    FWBIN="$HERE/../fw/build/fw.bin"
    precheck; stage uEnv-image.txt "$FWBIN"
    arm "hook uEnv-image.txt + fw.bin (WDT 16 s, net-fail ~30 s, rx-idle 600 s), scratch0 armed"
    reboot_to_fw
    fw_checks "$trial"
    if [ "$trial" = r5 ]; then
        TC=$(date +%s.%N); log "\$ udp reset (token)"; udp reset 2 2>&1 | tee -a "$LOG"
    else
        TC=$(date +%s.%N); log "\$ udp wdtstop (token)"; udp wdtstop 2 2>&1 | tee -a "$LOG"
    fi
    wait_linux "$TC"
    collect; neutralise; pps_wait ;;
fw)   # BB_RUN: a command run on this host while the firmware is up
    FWBIN="$HERE/../fw/build/fw.bin"
    precheck; stage uEnv-image.txt "$FWBIN"
    arm "hook uEnv-image.txt + fw.bin (WDT 16 s, net-fail ~30 s, rx-idle 600 s), scratch0 armed"
    reboot_to_fw
    udp stats 2 2>&1 | tee -a "$LOG"
    log "\$ ${BB_RUN:-true}"; bash -c "${BB_RUN:-true}" 2>&1 | tee -a "$LOG"
    udp stats 2 2>&1 | tee -a "$LOG"
    TC=$(date +%s.%N); log "\$ udp reset (token)"; udp reset 2 2>&1 | tee -a "$LOG"
    wait_linux "$TC"
    collect; neutralise; pps_wait ;;
cleanup)
    push_tools
    neutralise
    run "rm -f /boot/firmware/bareboot.bin && sync; ls -la /boot/firmware/"
    run "sudo -n python3 /dev/shm/bbctl.py status"
    run "rm -f /dev/shm/bbctl.py /dev/shm/bb-uEnv.txt /dev/shm/bb-image.bin /dev/shm/regpeek.py /dev/shm/rtcdbg.py; ls /dev/shm" ;;
*)
    echo "usage: bbtrial.sh precheck|r1|r2a|r2|r3|r4|r5|r6|fw|status|cleanup" >&2; exit 1 ;;
esac
log "done: $trial (log $LOG)"
