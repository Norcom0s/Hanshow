# Hanshow Nebular 350R-N - eigene Firmware (Flash-Boot)
#
# Braucht das Telink-B85-SDK und die tc32-Toolchain aus atc1441/ATC_TLSR_Paper:
#   ../../tools/get_sdk.sh            (klont nach ../../sdk/ATC_TLSR_Paper)
#   make                              (oder make SDK=/pfad/zu/ATC_TLSR_Paper/Firmware)
#   make UPDATE_S=60                  (Bildintervall in Sekunden, Standard 600)

SDK ?= ../../sdk/ATC_TLSR_Paper/Firmware
TC32 ?= $(SDK)/tc32_linux/bin/tc32-elf-
UPDATE_S ?= 600
FLIP_X ?= 0
FLIP_Y ?= 0

CC := $(TC32)gcc
LD := $(TC32)ld
OBJCOPY := $(TC32)objcopy
SIZE := $(TC32)size

OUT := build
NAME := hsfw

CFLAGS := -DCHIP_TYPE=CHIP_TYPE_8258 -ffunction-sections -fdata-sections -Wall -Os \
          -fpack-struct -fshort-enums -finline-small-functions -std=gnu99 -funsigned-char \
          -fshort-wchar -fms-extensions -Wno-unused \
          -DUPDATE_INTERVAL_S=$(UPDATE_S) -DFB_FLIP_X=$(FLIP_X) -DFB_FLIP_Y=$(FLIP_Y) \
          -I$(SDK)/components -Isrc

APP_SRCS := src/main.c src/board.c src/epd.c src/fb.c
SDK_SRCS := $(addprefix $(SDK)/components/drivers/8258/, \
              adc.c analog.c bsp.c clock.c flash.c gpio_8258.c timer.c)

APP_OBJS := $(patsubst src/%.c,$(OUT)/%.o,$(APP_SRCS))
SDK_OBJS := $(patsubst $(SDK)/components/drivers/8258/%.c,$(OUT)/sdk/%.o,$(SDK_SRCS))
COMMON_OBJS := $(OUT)/common/string.o
ASM_OBJS := $(OUT)/cstartup_825x.o $(OUT)/div_mod.o
OBJS := $(ASM_OBJS) $(APP_OBJS) $(SDK_OBJS) $(COMMON_OBJS)

all: $(OUT)/$(NAME).bin

# RAM-Testvariante (per SWS ins SRAM laden, Flash bleibt unberuehrt)
ram: $(OUT)/$(NAME)_ram.bin

$(OUT)/%.o: src/%.c src/*.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c -o $@ $<

$(OUT)/sdk/%.o: $(SDK)/components/drivers/8258/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c -o $@ $<

$(OUT)/common/%.o: $(SDK)/components/common/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c -o $@ $<

$(OUT)/cstartup_825x.o: $(SDK)/static_src/cstartup_825x.S
	@mkdir -p $(dir $@)
	$(CC) -DMCU_STARTUP_825X -c -o $@ $<

$(OUT)/div_mod.o: $(SDK)/components/boot/div_mod.S
	@mkdir -p $(dir $@)
	$(CC) -DMCU_STARTUP_825X -c -o $@ $<

$(OUT)/$(NAME).elf: $(OBJS)
	$(LD) --gc-sections -L $(SDK)/components/proj_lib -T src/boot.link \
	      -Map $(OUT)/$(NAME).map -o $@ $(OBJS) -llt_8258
	$(SIZE) $@

$(OUT)/$(NAME).bin: $(OUT)/$(NAME).elf
	$(OBJCOPY) -O binary $< $@
	python3 $(SDK)/make/tl_firmware_tools.py add_crc $@

$(OUT)/$(NAME)_ram.elf: $(OBJS) src/boot_ram.link
	$(LD) --gc-sections -L $(SDK)/components/proj_lib -T src/boot_ram.link \
	      -Map $(OUT)/$(NAME)_ram.map -o $@ $(OBJS) -llt_8258
	$(SIZE) $@

$(OUT)/$(NAME)_ram.bin: $(OUT)/$(NAME)_ram.elf
	$(OBJCOPY) -O binary $< $@

clean:
	rm -rf $(OUT)

.PHONY: all ram clean
