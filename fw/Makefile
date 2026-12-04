# SPDX-License-Identifier: MIT-0
# Bare-metal image for the BeagleBone Black. The boot hook (../boot/hook) runs
#   load mmc 0:1 0x84000000 /bareboot.bin; go 0x84000000
# so build/fw.bin is installed as /bareboot.bin on that partition.
LOAD_ADDR ?= 0x84000000
VERSION ?= $(shell git describe --always --dirty 2>/dev/null || echo unknown)
HOSTCC ?= cc

B := build
SRC_C := main.c hw.c cpsw.c cpts.c tsq.c ptpm.c meas.c prut.c tb.c uart.c exp.c status.c cmd.c eth.c \
  proto.c lib.c \
  clock.c nmea.c ubx.c ntp.c ntpc.c ptp.c txg.c div.c i2c.c ds3231.c tcxo.c tblpack.c estore.c \
  pru.c pru_proto.c pru_time.c pru_images.c
vpath %.c ../pru
SRC_S := vectors.S start.S divrt.S
OBJ := $(SRC_C:%.c=$(B)/%.o) $(SRC_S:%.S=$(B)/%.o)

TARGET := --target=armv7a-none-eabi -mcpu=cortex-a8 -marm -mfloat-abi=soft -mfpu=none
# The MMU is off, so all memory is strongly ordered: an unaligned access faults.
CFLAGS := $(TARGET) -std=gnu11 -O2 -g -ffreestanding -nostdlib -mno-unaligned-access \
  -ffunction-sections -fdata-sections -fno-unwind-tables -fno-asynchronous-unwind-tables \
  -Wall -Wextra -Werror -I../pru -DVERSION='"$(VERSION)"' $(EXTRA)

all: $(B)/fw.bin

$(B)/%.o: %.c $(wildcard *.h ../pru/*.h) | $(B)
	clang $(CFLAGS) -c -o $@ $<

$(B)/%.o: %.S | $(B)
	clang $(TARGET) -c -o $@ $<

$(B)/fw.elf: $(OBJ) fw.ld
	ld.lld -T fw.ld --defsym=LOAD_ADDR=$(LOAD_ADDR) --gc-sections -Map $(B)/fw.map -o $@ $(OBJ)
	llvm-size $@

$(B)/fw.bin: $(B)/fw.elf
	llvm-objcopy -O binary $< $@.tmp
	@# the boot hook checks this word before it jumps
	@test "$$(od -An -tx4 -j32 -N4 $@.tmp | tr -d ' ')" = 31544242 || { echo "no boot magic at 0x20"; exit 1; }
	mv $@.tmp $@

test: | $(B)
	$(HOSTCC) -std=gnu11 -O2 -Wall -Wextra -Werror -I. -o $(B)/host_test \
	  test/host_test.c proto.c lib.c cmd.c eth.c tsq.c ptpm.c ptp.c meas.c
	$(B)/host_test
	$(HOSTCC) -std=gnu11 -O2 -Wall -Wextra -Werror -I. -o $(B)/clock_test \
	  test/clock_test.c clock.c nmea.c ubx.c ntp.c ptp.c txg.c div.c proto.c lib.c -lm
	$(B)/clock_test
	$(HOSTCC) -std=gnu11 -O2 -Wall -Wextra -Werror -I. -I../pru -o $(B)/tcxo_test \
	  test/tcxo_test.c tcxo.c -lm
	$(B)/tcxo_test
	$(HOSTCC) -std=gnu11 -O2 -Wall -Wextra -Werror -I. -o $(B)/ds3231_test \
	  test/ds3231_test.c ds3231.c nmea.c
	$(B)/ds3231_test
	$(HOSTCC) -std=gnu11 -O2 -Wall -Wextra -Werror -I. -I../pru -o $(B)/estore_test \
	  test/estore_test.c estore.c tblpack.c tcxo.c lib.c -lm
	$(B)/estore_test
	$(HOSTCC) -std=gnu11 -O2 -Wall -Wextra -Werror -I. -o $(B)/ntpc_test \
	  test/ntpc_test.c ntpc.c ntp.c proto.c lib.c
	$(B)/ntpc_test

$(B):
	mkdir -p $(B)

clean:
	rm -rf $(B)

.PHONY: all test clean
