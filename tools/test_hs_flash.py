#!/usr/bin/env python3
"""Offline-Test fuer hs_flash.Flasher gegen einen simulierten Chip mit Bitfehlern.

Prueft das PC-Protokoll (Puffer-CRC, Nachsenden, Parameter-CRC, Befehlsfolge),
nicht die Firmware selbst. Aufruf: python3 tools/test_hs_flash.py [image.bin]
"""
import random
import struct
import sys
import zlib

import hs_flash as hf


class FakeChip:
    def __init__(self, flip_rate, seed=1):
        self.mem = bytearray(0x10000)
        self.flash = bytearray(b"\xff" * 0x80000)
        self.rng = random.Random(seed)
        self.flip_rate = flip_rate
        self.flips = 0
        self.mem[0xF800:0xF804] = b"HSFL"
        self.erased = set()

    def _off(self, addr):
        assert 0x840000 <= addr < 0x850000, hex(addr)
        return addr - 0x840000

    def write(self, addr, data):
        o = self._off(addr)
        for i, b in enumerate(data):
            if self.rng.random() < self.flip_rate:
                b ^= 1 << self.rng.randrange(8)
                self.flips += 1
            self.mem[o + i] = b
        if o <= 0xF804 < o + len(data) and self.mem[0xF804]:
            self.execute()

    def read_retry(self, addr, n):
        o = self._off(addr)
        return bytes(self.mem[o:o + n])

    def mb32(self, off):
        return struct.unpack_from("<I", self.mem, 0xF800 + off)[0]

    def execute(self):
        m = 0xF800
        cmd = self.mem[m + 4]
        a, n = self.mb32(8), self.mb32(12)
        st = 0
        if zlib.crc32(bytes([cmd]) + struct.pack("<II", a, n)) & 0xFFFFFFFF != self.mb32(0x18):
            st = 0x81
        elif cmd == hf.CMD_ID:
            self.mem[m + 0x14:m + 0x18] = bytes([0xEB, 0x60, 0x13, 0x00])
        elif cmd == hf.CMD_BUFCRC:
            buf = self.mem[0x6000:0x6000 + n]
            for b in range(16):
                struct.pack_into("<I", self.mem, m + 0x20 + 4 * b, zlib.crc32(buf[b * 256:(b + 1) * 256]) & 0xFFFFFFFF)
            struct.pack_into("<I", self.mem, m + 0x10, zlib.crc32(buf) & 0xFFFFFFFF)
        elif cmd == hf.CMD_ERASE:
            assert a % 4096 == 0
            self.flash[a:a + 4096] = b"\xff" * 4096
            self.erased.add(a)
        elif cmd == hf.CMD_PROGRAM:
            assert a in self.erased or all(x == 0xFF for x in self.flash[a:a + n])
            for i in range(n):
                self.flash[a + i] &= self.mem[0x6000 + i]
        elif cmd == hf.CMD_FLASHCRC:
            struct.pack_into("<I", self.mem, m + 0x10, zlib.crc32(self.flash[a:a + n]) & 0xFFFFFFFF)
        else:
            st = 0x87
        self.mem[m + 5] = st
        self.mem[m + 4] = 0
        self.mem[m + 6] = (self.mem[m + 6] + 1) & 0xFF


def run(image, flip_rate):
    chip = FakeChip(flip_rate)
    f = hf.Flasher(chip, log=lambda *_: None, timeout=1)
    f.wait_ready()
    assert f.flash_id()[2] == 0x13
    f.program(image)
    assert f.flash_crc(0, len(image)) == zlib.crc32(image) & 0xFFFFFFFF
    assert bytes(chip.flash[:len(image)]) == image
    return chip.flips


def main():
    if len(sys.argv) > 1:
        image = open(sys.argv[1], "rb").read()
    else:
        image = bytes(random.Random(5).randrange(256) for _ in range(14812))
    hf.check_image(image) if image[8:12] == b"KNLT" else None
    for rate in (0.0, 0.001, 0.005):
        flips = run(image, rate)
        print(f"Bitfehlerrate {rate}: {flips} gekippte Bytes, Flash-Inhalt korrekt")
    print("OK")


if __name__ == "__main__":
    main()
