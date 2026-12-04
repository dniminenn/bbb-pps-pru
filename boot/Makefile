CC      := clang
LD      := ld.lld
OBJCOPY := llvm-objcopy
OBJDUMP := llvm-objdump

ARCH    := --target=armv7a-none-eabi -mcpu=cortex-a8 -marm -mfloat-abi=soft -mfpu=none
CFLAGS  := $(ARCH) -ffreestanding -nostdlib -fno-builtin -fno-vectorize -fno-slp-vectorize \
           -fno-unwind-tables -fno-asynchronous-unwind-tables -O2 -Wall -Wextra -Werror
B       := build

all: $(B)/bareboot-probe.bin $(B)/bareboot-hang.bin

$(B)/%-probe.o: %.c bb.h | $(B)
	$(CC) $(CFLAGS) -DBB_IMAGE_KIND=1 -c $< -o $@
$(B)/%-probe.o: %.S bb.h | $(B)
	$(CC) $(CFLAGS) -DBB_IMAGE_KIND=1 -c $< -o $@
$(B)/%-hang.o: %.c bb.h | $(B)
	$(CC) $(CFLAGS) -DBB_IMAGE_KIND=2 -c $< -o $@
$(B)/%-hang.o: %.S bb.h | $(B)
	$(CC) $(CFLAGS) -DBB_IMAGE_KIND=2 -c $< -o $@

$(B)/bareboot-%.elf: $(B)/start-%.o $(B)/probe-%.o link.ld
	$(LD) -T link.ld --no-undefined -o $@ $(B)/start-$*.o $(B)/probe-$*.o
	$(OBJDUMP) -d $@ > $(B)/bareboot-$*.lst

$(B)/bareboot-%.bin: $(B)/bareboot-%.elf
	$(OBJCOPY) -O binary $< $@

$(B):
	mkdir -p $@

clean:
	rm -rf $(B)

.PHONY: all clean
.SECONDARY:
