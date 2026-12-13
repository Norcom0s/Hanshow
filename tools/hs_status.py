#!/usr/bin/env python3
"""Beobachtet die hsfw-Firmware ueber SWS, ohne in den Flash zu schreiben.

Optional Reset (--reset, Start aus dem Flash), dann alle ~1 s: SWS-Takt setzen,
Chip-ID lesen. Wenn der Chip wach ist, die analogen Zustandsregister lesen:
0x35 verbleibende Schlafabschnitte, 0x36 letzte Refresh-Dauer (0,1 s),
0x37/0x38 Bildzaehler, 0x39 Magic (0xA5). Im Deep Sleep antwortet der Chip nicht.

Aufruf: py hs_status.py --reset --minutes 12
"""
import argparse
import time

from sws import SWS


def analog_read(d, addr):
    d.write(0x00B8, [addr])
    d.write(0x00BA, [0x40])
    time.sleep(0.002)
    v = d.read_retry(0x00B9, 1)[0]
    d.write(0x00BA, [0x00])
    return v


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", default="COM8")
    ap.add_argument("--minutes", type=float, default=12)
    ap.add_argument("--reset", action="store_true", help="vorher Reset ueber RTS (Start aus dem Flash)")
    a = ap.parse_args()

    d = SWS.attach(a.port, 230400)
    t0 = time.time()
    try:
        if a.reset:
            d.reset_run()
            print("00:00 Reset ausgeloest")
        awake = False
        last = None
        while time.time() - t0 < a.minutes * 60:
            stamp = time.strftime("%M:%S", time.gmtime(time.time() - t0))
            try:
                d.s.baudrate = 230400
                d.set_speed(0x60, 1000000, repeat=2)
                cid = d.read(0x007E, 2)
            except IOError:
                cid = b""
            if cid == b"\x62\x55":
                try:
                    regs = [analog_read(d, r) for r in range(0x35, 0x3A)]
                except IOError:
                    regs = None
                if not awake:
                    print(f"{stamp} wach")
                awake = True
                if regs and regs != last:
                    cnt = regs[2] | (regs[3] << 8)
                    print(f"{stamp}   Abschnitte={regs[0]} Refresh={regs[1] / 10:.1f}s Bild={cnt} Magic={regs[4]:02x}")
                    last = regs
            else:
                if awake:
                    print(f"{stamp} schlaeft (keine SWS-Antwort)")
                awake = False
            time.sleep(0.5)
        print("Ende.")
    finally:
        d.close()


if __name__ == "__main__":
    main()
