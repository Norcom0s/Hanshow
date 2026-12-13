# SWS-Flasher (RAM-Boot) fuer Hanshow Nebular 350R-N
# Nutzt startup.S, link.ld und tlsr825x.h aus ../displaytest.
SDK ?= ../../sdk/ATC_TLSR_Paper/Firmware
TC32 ?= $(SDK)/tc32_linux/bin/tc32-elf-
CC := $(TC32)gcc
OBJCOPY := $(TC32)objcopy
SIZE := $(TC32)size
DT := ../displaytest

CFLAGS := -Os -std=gnu99 -ffunction-sections -fdata-sections -fno-builtin \
          -fno-common -fno-jump-tables -Wall -Wextra -I$(DT)/include
LDFLAGS := -nostartfiles -nostdlib -Wl,--gc-sections -T $(DT)/link.ld

all: build/flasher.bin

build/flasher.elf: $(DT)/src/startup.S src/main.c $(DT)/include/tlsr825x.h $(DT)/link.ld
	mkdir -p build
	$(CC) $(CFLAGS) $(LDFLAGS) -Wl,-Map,build/flasher.map -o $@ $(DT)/src/startup.S src/main.c
	$(SIZE) $@

build/flasher.bin: build/flasher.elf
	$(OBJCOPY) -O binary $< $@

clean:
	rm -rf build

.PHONY: all clean
