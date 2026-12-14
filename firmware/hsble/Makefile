# Hanshow Nebular 350R-N - eigene Firmware mit Bluetooth LE (hsble)
#
# Braucht das Telink-B85-SDK und die tc32-Toolchain aus atc1441/ATC_TLSR_Paper:
#   ../../tools/get_sdk.sh            (klont nach ../../sdk/ATC_TLSR_Paper)
#   make                              (build/hsble.bin)
#   make ADV_MS=1000                  (Werbeintervall in ms, Standard 2000)

SDK ?= ../../sdk/ATC_TLSR_Paper/Firmware
TC32 ?= $(SDK)/tc32_linux/bin/tc32-elf-
ADV_MS ?= 2000
FLIP_X ?= 0
FLIP_Y ?= 0

CC := $(TC32)gcc
LD := $(TC32)ld
OBJCOPY := $(TC32)objcopy
SIZE := $(TC32)size
NM := $(TC32)nm

OUT := build
NAME := hsble

CFLAGS := -DCHIP_TYPE=CHIP_TYPE_8258 -ffunction-sections -fdata-sections -Wall -Os \
          -fpack-struct -fshort-enums -finline-small-functions -std=gnu99 -funsigned-char \
          -fshort-wchar -fms-extensions -Wno-unused -fno-jump-tables \
          -DADV_INTERVAL_MS=$(ADV_MS) -DEPD_WAIT_SUSPEND=0 -DFB_FLIP_X=$(FLIP_X) -DFB_FLIP_Y=$(FLIP_Y) \
          -I$(SDK)/components -Isrc

APP_SRCS := src/main.c src/app_att.c src/img.c src/board.c src/epd.c src/fb.c
SDK_DRV := rf_pa.c adc.c analog.c bsp.c clock.c flash.c gpio_8258.c timer.c
SDK_VENDOR := blt_common.c
SDK_COMMON := string.c utility.c

APP_OBJS := $(patsubst src/%.c,$(OUT)/%.o,$(APP_SRCS))
SDK_OBJS := $(addprefix $(OUT)/sdk/,$(SDK_DRV:.c=.o)) \
            $(addprefix $(OUT)/vendor/,$(SDK_VENDOR:.c=.o)) \
            $(addprefix $(OUT)/common/,$(SDK_COMMON:.c=.o))
ASM_OBJS := $(OUT)/cstartup_825x.o $(OUT)/div_mod.o
OBJS := $(ASM_OBJS) $(APP_OBJS) $(SDK_OBJS)

all: $(OUT)/$(NAME).bin

$(OUT)/%.o: src/%.c src/*.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c -o $@ $<

$(OUT)/sdk/%.o: $(SDK)/components/drivers/8258/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c -o $@ $<

$(OUT)/vendor/%.o: $(SDK)/components/vendor/common/%.c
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

$(OUT)/$(NAME).elf: $(OBJS) src/boot.link
	$(LD) --gc-sections -L $(SDK)/components/proj_lib -T src/boot.link \
	      -Map $(OUT)/$(NAME).map -o $@ $(OBJS) -llt_8258
	$(SIZE) $@
	@python3 ../../tools/check_ram.py $(NM) $@

$(OUT)/$(NAME).bin: $(OUT)/$(NAME).elf
	$(OBJCOPY) -O binary $< $@
	python3 $(SDK)/make/tl_firmware_tools.py add_crc $@

clean:
	rm -rf $(OUT)

.PHONY: all clean
