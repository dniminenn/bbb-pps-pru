#!/usr/bin/env bash
# Runs the bareboot hook files through a U-Boot v2019.04 sandbox using the board's extracted 2019 env.
# usage: run-hook-tests.sh UBOOT_TREE WORKDIR
set -uo pipefail
UB=${1:?uboot tree}; W=${2:?workdir}
HERE=$(cd "$(dirname "$0")" && pwd); BARE=$(dirname "$HERE")
ENV2019=${ENV2019:-$W/../env_emmc_2019.txt}
FATSRC=${FATSRC:-$W/../fatsrc}
UNAME=6.6.58-ti-rt-arm32-r12
mkdir -p "$W/cases"; cd "$W"
sed -f "$HERE/rewrite.sed" "$ENV2019" > env2019.sbx.txt

# ext4 root (p3) with a minimal /boot/uEnv.txt and dummy kernel/dtb
rm -rf rootsrc; mkdir -p rootsrc/boot/dtbs/$UNAME
printf 'uname_r=%s\nconsole=ttyS0,115200n8\ncmdline=fsck.repair=yes earlycon coherent_pool=1M net.ifnames=0 lpj=1990656 rng_core.default_quality=100 intel_idle.max_cstate=0 processor.max_cstate=1 idle=poll\n' $UNAME > rootsrc/boot/uEnv.txt
head -c 4096 /dev/zero > rootsrc/boot/vmlinuz-$UNAME
head -c 1024 /dev/zero > rootsrc/boot/dtbs/$UNAME/am335x-boneblack.dtb
rm -f root.img; mkfs.ext4 -q -F -d rootsrc root.img 73728K

mkdisk() {  # $1 out, then name=path pairs for the FAT root
    local out=$1; shift
    rm -f fat.img; mkfs.fat -F 32 -n BOOT -C fat.img 36864 >/dev/null
    mcopy -i fat.img -s "$FATSRC"/* ::/
    local kv; for kv in "$@"; do mcopy -i fat.img "${kv#*=}" "::/${kv%%=*}"; done
    rm -f "$out"; truncate -s 128M "$out"
    printf 'label: dos\n8192,73728,c,*\n81920,32768,82\n114688,,83\n' | sfdisk -q "$out"
    dd if=fat.img of="$out" bs=512 seek=8192 conv=notrunc status=none
    dd if=root.img of="$out" bs=512 seek=114688 conv=notrunc status=none
}

# Board runtime state before bootcmd: bootcount, board id, RTC/WDT/PRCM values at the rewritten addresses.
PRE='host load hostfs - 0x01000000 env2019.sbx.txt; env import -t 0x01000000 ${filesize}; setenv bootcount 2; setenv board_name A335BNLT; setenv board_rev 00C0; setenv boot_targets mmc0 legacy_mmc0; mw.l 0x10e004d4 2; mw.l 0x10e35048 4444; mw.l 0x10e35024 20; mw.l 0x10e3502c ffe20000; mw.l 0x10e35028 fff00000; mw.l 0x10e00f08 1; mw.l 0x10e00800 2; mw.l 0x10e3e068 020001b0'

runcase() {  # $1 name, $2 s0 value, $3 extra pre-commands, rest: FAT files name=path
    local name=$1 s0=$2 extra=$3; shift 3
    local d="cases/$name"; mkdir -p "$d"
    mkdisk "$d/mmc0.img" "$@"
    ( cd "$d" && cp ../../env2019.sbx.txt . && \
      timeout 60 "$UB/u-boot" -d "$UB/u-boot.dtb" \
        -c "$PRE; mw.l 0x10e3e060 $s0; $extra run bootcmd; echo BB_END_OF_BOOTCMD; md.l 0x10e3e060 1" \
        < <(sleep 90) > console.txt 2>&1; echo "exit=$?" >> console.txt )
    rm -f "$d/mmc0.img"
    printf '%-22s ' "$name"
    grep -aE 'BBTEST|## Application terminated|Running uenvcmd|syntax error|Unknown command|## Error|## Starting|Running uname_boot|BB_END_OF_BOOTCMD|^10e3e060:|^exit=' "$d/console.txt" \
        | sed -E 's/\x1b\[[0-9;]*m//g' | tr '\n' '|' ; echo
    grep -aoE 'debug: \[console=[^]]*\]' "$d/console.txt" | head -1 | sed 's/^/    /'
}

H="$BARE/hook"
sed -f "$HERE/rewrite.sed" "$H/uEnv-report.txt" > report.sbx.txt
sed -f "$HERE/rewrite.sed" "$H/uEnv-image.txt" > image.sbx.txt
diff "$H/uEnv-report.txt" report.sbx.txt > rewrite-report.diff
diff "$H/uEnv-image.txt" image.sbx.txt > rewrite-image.diff
cp "$BARE/build/bareboot-probe.bin" good.bin
cp good.bin badmagic.bin; printf 'XXXX' | dd of=badmagic.bin bs=1 seek=32 conv=notrunc status=none
# malformed variants of the image hook
head -c 150 image.sbx.txt > trunc-uenvcmd.txt                # cut inside the uenvcmd line, no "fi"
head -c $(( $(wc -c < image.sbx.txt) - 40 )) image.sbx.txt > trunc-last.txt   # last line cut, no newline
sed 's/$/\r/' image.sbx.txt > crlf.txt
head -c -1 image.sbx.txt > nonl.txt
sed 's/mw.l 0x10e3e06c/mwx.l 0x10e3e06c/' image.sbx.txt > unknown-cmd.txt
sed 's/^uenvcmd=if itest.l/uenvcmd=if itset.l/' image.sbx.txt > unknown-uenvcmd.txt
sed 's/; fi$/; fi; fi/' image.sbx.txt > extra-fi.txt
: > empty.txt
head -c 3000 /dev/urandom > garbage.txt
A=0x5afeb007

echo "== cases (key console lines | separated)"
runcase absent              0         ''
runcase unarmed-image       0         ''  uEnv.txt=image.sbx.txt bareboot.bin=good.bin
runcase unarmed-report      0         ''  uEnv.txt=report.sbx.txt
runcase armed-report        $A        ''  uEnv.txt=report.sbx.txt
runcase armed-consume-fails $A        'setenv bbtest_drop_mw 0x10e3e060;' uEnv.txt=image.sbx.txt bareboot.bin=good.bin
runcase armed-no-image      $A        ''  uEnv.txt=image.sbx.txt
runcase armed-bad-magic     $A        ''  uEnv.txt=image.sbx.txt bareboot.bin=badmagic.bin
runcase armed-good-image    $A        ''  uEnv.txt=image.sbx.txt bareboot.bin=good.bin
runcase armed-image-returns $A 'setenv bbtest_go_returns 1;' uEnv.txt=image.sbx.txt bareboot.bin=good.bin
runcase consumed-good-image 0x0b5e0002 '' uEnv.txt=image.sbx.txt bareboot.bin=good.bin
for m in trunc-uenvcmd trunc-last crlf nonl unknown-cmd unknown-uenvcmd extra-fi empty garbage; do
    runcase "bad-$m" $A '' uEnv.txt=$m.txt bareboot.bin=good.bin
done
