#!/usr/bin/env python3
"""Firmware dauerhaft in den Flash des Hanshow 350R-N schreiben (ueber SWS).

Ablauf:
  1. Flasher (firmware/flasher/build/flasher.bin) per RAM-Boot starten.
  2. Flash-ID lesen.
  3. Je 4-KB-Sektor: Daten per SWS in den SRAM-Puffer, der Flasher prueft sie
     per CRC32 (fehlerhafte 256-Byte-Bloecke werden neu gesendet), loescht den
     Sektor, programmiert, liest zurueck.
  4. CRC32 ueber den gesamten Flash-Bereich vergleichen.
  5. Reset -> die neue Firmware startet aus dem Flash.

Ohne --write wird nur die Verbindung und die Flash-ID geprueft (nichts geschrieben).

Aufruf (Windows, COM8, Versorgung aus Batterie/3-V-Netzteil):
  py hs_flash.py ..\\firmware\\hsfw\\build\\hsfw.bin               # Probelauf
  py hs_flash.py ..\\firmware\\hsfw\\build\\hsfw.bin --write       # schreiben
"""
import argparse
import os
import struct
import sys
import time
import zlib

MB = 0x84F800
BUF = 0x846000
BUF_SIZE = 4096
BLK = 256
SWS_BLOCK = 128
FW_LIMIT = 0x40000          # Firmware nur in die untere Flash-Haelfte

CMD_ID, CMD_BUFCRC, CMD_ERASE, CMD_PROGRAM, CMD_FLASHCRC, CMD_READ = 1, 2, 3, 4, 5, 6
STATUS_TEXT = {
    0x00: "ok", 0x81: "Parameter-CRC falsch", 0x82: "ungueltiges Argument", 0x83: "SPI-Fehler",
    0x84: "Sektor nach dem Loeschen nicht leer", 0x85: "Zuruecklesen nach dem Programmieren falsch",
    0x86: "Zeitueberschreitung im Flash", 0x87: "unbekannter Befehl", 0x88: "kein Flash gefunden",
}


class FlashError(RuntimeError):
    pass


class Flasher:
    """Spricht ueber ein SWS-Objekt (write/read_retry) mit dem RAM-Flasher."""

    def __init__(self, d, log=print, timeout=10.0):
        self.d = d
        self.log = log
        self.timeout = timeout
        self.seq = 0

    def read(self, addr, n):
        out = bytearray()
        for off in range(0, n, 16):
            out += self.d.read_retry(addr + off, min(16, n - off))
        return bytes(out)

    def read_stable(self, addr, n, tries=6):
        """Zweimal gleich gelesen = gueltig (SWS-Lesen kann einzelne Bits verlieren)."""
        last = None
        for _ in range(tries):
            try:
                cur = self.read(addr, n)
            except IOError:
                continue
            if cur == last:
                return cur
            last = cur
        raise FlashError(f"Lesen bei 0x{addr:06x} instabil")

    def wait_ready(self):
        t = time.time()
        while time.time() - t < self.timeout:
            try:
                if self.read(MB, 4) == b"HSFL":
                    self.seq = self.read_stable(MB + 6, 1)[0]
                    return
            except IOError:
                pass
            time.sleep(0.05)
        raise FlashError("Flasher meldet sich nicht (Mailbox ohne HSFL)")

    def command(self, cmd, addr=0, length=0, timeout=None):
        params = struct.pack("<II", addr, length)
        pcrc = zlib.crc32(bytes([cmd]) + params) & 0xFFFFFFFF
        for attempt in range(5):
            self.d.write(MB + 8, list(params))
            self.d.write(MB + 0x18, list(struct.pack("<I", pcrc)))
            if self.read_stable(MB + 8, 8) != params or self.read_stable(MB + 0x18, 4) != struct.pack("<I", pcrc):
                continue
            self.d.write(MB + 4, [cmd])
            expected = (self.seq + 1) & 0xFF
            t = time.time()
            while True:
                hdr = self.read_stable(MB + 4, 3)
                if hdr[0] == 0 and hdr[2] == expected:
                    break
                if time.time() - t > (timeout or self.timeout):
                    raise FlashError(f"Befehl {cmd} haengt (cmd={hdr[0]} status={hdr[1]} seq={hdr[2]})")
                time.sleep(0.02)
            self.seq = expected
            status = hdr[1]
            if status == 0x81:          # Parameter unterwegs gekippt -> nochmal
                continue
            if status != 0:
                raise FlashError(f"Befehl {cmd} @0x{addr:06x}: {STATUS_TEXT.get(status, hex(status))}")
            return
        raise FlashError(f"Befehl {cmd}: Parameter kamen nicht sauber an")

    def result(self):
        return struct.unpack("<I", self.read_stable(MB + 0x10, 4))[0]

    def flash_id(self):
        self.command(CMD_ID)
        return self.read_stable(MB + 0x14, 4)

    def upload(self, data, rounds=10):
        """Daten in den SRAM-Puffer, bis alle 256-Byte-Bloecke per CRC stimmen."""
        for off in range(0, len(data), SWS_BLOCK):
            self.d.write(BUF + off, list(data[off:off + SWS_BLOCK]))
        want = [zlib.crc32(data[o:o + BLK]) & 0xFFFFFFFF for o in range(0, BUF_SIZE, BLK)]
        for rnd in range(rounds):
            self.command(CMD_BUFCRC, 0, len(data))
            got = struct.unpack("<16I", self.read_stable(MB + 0x20, 64))
            bad = [i for i in range(len(want)) if i * BLK < len(data) and got[i] != want[i]]
            if not bad:
                if self.result() != (zlib.crc32(data) & 0xFFFFFFFF):
                    continue
                return rnd
            for i in bad:
                # fehlerhaften Block zuruecklesen und nur die falschen Bytes einzeln nachschreiben
                o = i * BLK
                n = min(BLK, len(data) - o)
                back = self.read(BUF + o, n)
                for k in range(n):
                    if back[k] != data[o + k]:
                        self.d.write(BUF + o + k, [data[o + k]])
        raise FlashError("Puffer laesst sich nicht fehlerfrei uebertragen")

    def program(self, image, base=0):
        for off in range(0, len(image), BUF_SIZE):
            chunk = image[off:off + BUF_SIZE]
            addr = base + off
            rounds = self.upload(chunk)
            self.command(CMD_ERASE, addr, timeout=5)
            self.command(CMD_PROGRAM, addr, len(chunk), timeout=10)
            self.log(f"  0x{addr:05x}: {len(chunk)} Bytes ok" + (f" ({rounds} Nachsendungen)" if rounds else ""))

    def flash_crc(self, addr, length):
        self.command(CMD_FLASHCRC, addr, length, timeout=30)
        return self.result()


def check_image(fw):
    if len(fw) < 0x20 or fw[8:12] != b"KNLT":
        raise FlashError("Kein TLSR825x-Image (Kennung KNLT bei 0x08 fehlt)")
    if len(fw) > FW_LIMIT:
        raise FlashError(f"Image zu gross ({len(fw)} > {FW_LIMIT} Bytes)")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("firmware")
    here = os.path.dirname(os.path.abspath(__file__))
    default_flasher = os.path.join(here, "flasher.bin")
    if not os.path.exists(default_flasher):
        default_flasher = os.path.join(here, "..", "firmware", "flasher", "build", "flasher.bin")
    ap.add_argument("--flasher", default=default_flasher, help="Flasher-Image (Standard: flasher.bin neben dem Skript)")
    ap.add_argument("--port", default="COM8")
    ap.add_argument("--write", action="store_true", help="wirklich in den Flash schreiben")
    ap.add_argument("--no-reset", action="store_true", help="nach dem Schreiben keinen Reset ausloesen")
    a = ap.parse_args()

    from ram_boot_sws import boot_image
    from sws import SWS

    fw = open(a.firmware, "rb").read()
    check_image(fw)
    crc = zlib.crc32(fw) & 0xFFFFFFFF
    print(f"Firmware {a.firmware}: {len(fw)} Bytes, CRC32 {crc:08x}")
    flasher_bin = open(a.flasher, "rb").read()

    d = SWS(a.port, 230400)
    try:
        print("Flasher per RAM-Boot starten ...")
        boot_image(d, flasher_bin, log=print)
        f = Flasher(d)
        f.wait_ready()
        jid = f.flash_id()
        print(f"Flash-ID {jid[0]:02x} {jid[1]:02x} {jid[2]:02x}, Status {jid[3]:02x}")
        if jid[2] != 0x13:
            raise FlashError("Unerwartete Flash-Groesse (erwartet 512 KB, ID-Byte 3 = 13)")
        if not a.write:
            print("Probelauf ok. Zum Schreiben --write angeben.")
            return
        t = time.time()
        print(f"Schreibe {len(fw)} Bytes ...")
        f.program(fw)
        got = f.flash_crc(0, len(fw))
        print(f"CRC32 im Flash {got:08x}, erwartet {crc:08x}")
        if got != crc:
            raise FlashError("CRC im Flash stimmt nicht!")
        print(f"Fertig in {time.time() - t:.0f} s.")
        if not a.no_reset:
            print("Reset - die Firmware startet jetzt aus dem Flash.")
            d.reset_run()
    except FlashError as e:
        sys.exit(f"FEHLER: {e}")
    finally:
        d.close()


if __name__ == "__main__":
    main()
