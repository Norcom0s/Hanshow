# Display-Testfirmware fuer Hanshow Nebular 350R-N (TLSR825x)
# Toolchain: Telink tc32-elf-gcc, z. B. aus github.com/atc1441/ATC_TLSR_Paper (Firmware/tc32_windows bzw. tc32_linux)
TC32 ?= tc32-elf-
CC := $(TC32)gcc
OBJCOPY := $(TC32)objcopy
SIZE := $(TC32)size

CFLAGS := -Os -std=gnu99 -ffunction-sections -fdata-sections -fno-builtin \
          -fno-common -fno-jump-tables -Wall -Wextra -Iinclude
LDFLAGS := -nostartfiles -nostdlib -Wl,--gc-sections -T link.ld

all: build/displaytest.bin

build/displaytest.elf: src/startup.S src/main.c include/tlsr825x.h link.ld
	mkdir -p build
	$(CC) $(CFLAGS) $(LDFLAGS) -Wl,-Map,build/displaytest.map -o $@ src/startup.S src/main.c
	$(SIZE) $@

build/displaytest.bin: build/displaytest.elf
	$(OBJCOPY) -O binary $< $@

clean:
	rm -rf build

.PHONY: all clean
