#!/bin/sh
# Holt Telink-B85-SDK + tc32-Toolchain (aus atc1441/ATC_TLSR_Paper) nach sdk/.
# Danach: make -C firmware/hsfw && make -C firmware/hsfw ram && make -C firmware/flasher
set -e
cd "$(dirname "$0")/.."
REV=903fd6174e858d5fdd70c7ad66cbce14c06c29f8
if [ ! -d sdk/ATC_TLSR_Paper ]; then
    git clone https://github.com/atc1441/ATC_TLSR_Paper sdk/ATC_TLSR_Paper
fi
git -C sdk/ATC_TLSR_Paper checkout -q "$REV"
chmod -R +x sdk/ATC_TLSR_Paper/Firmware/tc32_linux/bin sdk/ATC_TLSR_Paper/Firmware/tc32_linux/lib/gcc sdk/ATC_TLSR_Paper/Firmware/tc32_linux/tc32-elf
echo "SDK bereit: sdk/ATC_TLSR_Paper/Firmware"
