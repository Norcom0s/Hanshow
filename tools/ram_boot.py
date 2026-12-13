#!/usr/bin/env python3
"""Laedt eine TLSR825x-Firmware ueber SWS ins SRAM und startet sie.

Der Flash wird dabei NICHT veraendert. Nach einem Reset (oder Strom weg)
ist die Firmware wieder verschwunden.

Verkabelung (Max' FT232R, 3,3 V):
    TXD --1k-- SWS        (SWS-Befehle)
    RXD ------ TX-Pad     (Textausgabe der Firmware, 460800 Baud)
    RTS ------ NRST       (Reset; mit --reset dtr stattdessen DTR)
    3V3 ------ VCC, GND -- GND

Ablauf und SWS-Kodierung nach niruvibes/nebular-rs (MIT, src/sws.rs, src/device.rs):
jedes UART-Byte bei 460800 Baud ist ein SWS-Bit (0x80 = 1, 0xFE = 0).

Aufruf:
    py ram_boot.py COM8 displaytest.bin
"""
import argparse
import sys
import time

import serial

BAUD = 460800
CHUNK = 128
RAM_LOAD = 0x40000  # SWS-Adresse von SRAM 0x840000


def encode_write(address, payload):
    header = [0x5A, (address >> 16) & 0xFF, (address >> 8) & 0xFF, address & 0xFF, 0x00]
    out = bytearray()
    for index, value in enumerate(header + list(payload)):
        out.append(0x80 if index == 0 else 0xFE)  # Kommando- bzw. Datenmarke
        for bit in range(7, -1, -1):
            out.append(0x80 if value & (1 << bit) else 0xFE)
        out.append(0xFE)
    out += b"\x80" * 9 + b"\xfe"  # Ende-Kommando
    return bytes(out)


class Sws:
    def __init__(self, port, reset_line):
        self.ser = serial.Serial()
        self.ser.port = port
        self.ser.baudrate = BAUD
        self.ser.timeout = 0.15
        self.ser.dtr = False
        self.ser.rts = False
        self.ser.open()
        self.reset_line = reset_line

    def _set_reset(self, active):
        if self.reset_line == "rts":
            self.ser.rts = active
        else:
            self.ser.dtr = active

    def write(self, address, data):
        for off in range(0, len(data), CHUNK):
            self.ser.write(encode_write(address + off, data[off:off + CHUNK]))
            self.ser.flush()

    def reset(self):
        self._set_reset(True)
        time.sleep(0.1)
        self._set_reset(False)

    def uart_test(self):
        """Schickt Text ueber die UART des Chips, nur per SWS-Registerzugriff (ohne Firmware)."""
        self.write(0x63, b"\xff")
        self.write(0x64, b"\xff\xff")
        self.write(0x66, b"\x86")
        for addr, data in [(0x60, b"\x04"), (0x60, b"\x00"), (0xC20, b"\x00"),
                           (0x94, b"\x03\x80\x0c\x00"), (0x98, b"\x00\x00"),
                           (0x58B, b"\x02"), (0x58A, b"\xfd"), (0x58E, b"\xfd"), (0x5AA, b"\x04")]:
            self.write(addr, data)
        self.ser.reset_input_buffer()
        for i, ch in enumerate(b"HANSHOW UART TEST\r\n" * 3):
            self.write(0x90 + (i & 3), bytes([ch]))
            time.sleep(0.002)
        time.sleep(0.5)
        return self.ser.read(4096)

    def activate(self):
        """Reset und CPU direkt nach dem Booten anhalten."""
        self.reset()
        self.write(0x6F, b"\x20")
        stop = encode_write(0x602, b"\x05")
        until = time.time() + 3.0
        while time.time() < until:
            self.ser.write(stop)
            self.ser.flush()
        self.write(0xB2, bytes([55]))
        self.write(0x602, b"\x05")
        self.write(0x63, b"\xff")
        self.write(0x64, b"\xff\xff")
        self.write(0x66, b"\x86")
        self.write(0x622, b"\x00")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("port", help="z. B. COM8")
    ap.add_argument("firmware", nargs="?", help="displaytest.bin")
    ap.add_argument("--uart-test", action="store_true",
                    help="nur den Rueckkanal TX-Pad -> RXD pruefen, ohne Firmware")
    ap.add_argument("--reset", choices=["rts", "dtr"], default="rts", help="Leitung an NRST (Standard: rts)")
    ap.add_argument("--listen", type=float, default=60.0, help="Sekunden auf Textausgabe warten")
    args = ap.parse_args()

    if args.uart_test:
        sws = Sws(args.port, args.reset)
        print("Stoppe CPU und sende Testtext ueber die Chip-UART ...")
        sws.activate()
        data = sws.uart_test()
        print("Empfangen:", data.decode("ascii", "backslashreplace") or "(nichts)")
        print("OK: Rueckkanal funktioniert." if b"HANSHOW UART TEST" in data
              else "Kein Testtext empfangen: RXD-Verkabelung (TX-Pad) pruefen.")
        sws.ser.close()
        return
    if not args.firmware:
        sys.exit("Bitte eine Firmware-Datei angeben (oder --uart-test).")
    fw = open(args.firmware, "rb").read()
    if len(fw) < 0x20 or fw[8:12] != b"KNLT":
        sys.exit("Das sieht nicht nach einem TLSR825x-Image aus (Kennung KNLT fehlt).")
    if len(fw) > 12288:
        sys.exit("Image zu gross fuer den RAM-Boot (max. 12 KB).")

    sws = Sws(args.port, args.reset)
    print(f"Stoppe CPU ueber SWS auf {args.port} ...")
    sws.activate()
    print(f"Lade {len(fw)} Bytes ins SRAM ...")
    sws.write(RAM_LOAD, fw)
    blocks = (len(fw) + 255) // 256
    sws.write(0x60C, bytes([blocks, blocks + 1]))  # Befehls-Cache auf RAM-Code einstellen
    sws.ser.reset_input_buffer()
    sws.write(0x602, b"\x88")  # CPU starten
    print("Gestartet. Ausgabe vom TX-Pad (Strg+C beendet):")

    until = time.time() + args.listen
    try:
        while time.time() < until:
            data = sws.ser.read(256)
            if data:
                sys.stdout.write(data.decode("ascii", "backslashreplace"))
                sys.stdout.flush()
                if b"FERTIG" in data or b"FEHLER" in data:
                    time.sleep(0.5)
                    sys.stdout.write(sws.ser.read(256).decode("ascii", "backslashreplace"))
                    break
    except KeyboardInterrupt:
        pass
    print("\nEnde. Achtung: kein Reset ausloesen, solange du das Bild pruefen willst.")
    sws.ser.close()


if __name__ == "__main__":
    main()
