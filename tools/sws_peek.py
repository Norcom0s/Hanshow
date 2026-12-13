#!/usr/bin/env python3
"""Liest per SWS aus dem laufenden Chip, OHNE Reset.

Port wird mit RTS/DTR inaktiv geoeffnet (kein NRST-Puls). Mit --set-speed wird
vorher bei 230400 Baud 0xB2 = 0x60 gesetzt (noetig, wenn die Firmware den Takt
oder den SWS-Teiler veraendert hat).

Aufruf: py sws_peek.py 0x84F800 0x60 [--set-speed] [--port COM8]
"""
import argparse

from sws import SWS


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("addr", type=lambda s: int(s, 0))
    ap.add_argument("n", type=lambda s: int(s, 0))
    ap.add_argument("--baud", type=int, default=1000000)
    ap.add_argument("--port", default="COM8")
    ap.add_argument("--set-speed", action="store_true", help="vorher 0xB2=0x60 bei 230400 setzen")
    a = ap.parse_args()

    if a.set_speed:
        d = SWS.attach(a.port, 230400)
        d.set_speed(0x60, a.baud)
    else:
        d = SWS.attach(a.port, a.baud)
    try:
        data = bytearray()
        for off in range(0, a.n, 16):
            data += d.read_retry(a.addr + off, min(16, a.n - off))
        for off in range(0, len(data), 16):
            row = data[off:off + 16]
            asc = "".join(chr(c) if 32 <= c < 127 else "." for c in row)
            print(f"{a.addr + off:06x}: {' '.join(f'{c:02x}' for c in row):<47}  {asc}")
    finally:
        d.close()


if __name__ == "__main__":
    main()
