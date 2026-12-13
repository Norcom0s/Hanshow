#!/usr/bin/env python3
"""RAM-Boot ueber SWS mit Zuruecklesen (funktioniert auf Max' Aufbau, Stand 2026-12-13).

Der Flash wird NICHT beschrieben. Geschrieben werden nur 0x00B2 (SWS-Speed),
0x0602 (CPU stop/start), 0x060C (Cache) und das SRAM.

Verkabelung: TXD -1k- SWS, RXD direkt an SWS, RTS an NRST, GND.
Versorgung NICHT ueber den 3,3-V-Ausgang des FT232R (reicht nicht fuer den
Display-Refresh), sondern Batterie oder eigenes 3-V-Netzteil.

Beim Schreiben langer Bloecke kippen ~40 einzelne Bits (vermutlich Luecken an
USB-Paketgrenzen). --repair schreibt diese Bytes einzeln nach und startet nur,
wenn danach alles stimmt.

Aufruf:  py ram_boot_sws.py displaytest.bin --repair [--port COM8] [--sha <SHA256>]
"""
import argparse
import hashlib
import sys
import time

from sws import SWS

BLOCK = 128


def hx(b):
    return " ".join(f"{x:02x}" for x in b)


def read_chunked(d, addr, n, step=16):
    out = bytearray()
    for off in range(0, n, step):
        out += d.read_retry(addr + off, min(step, n - off))
    return bytes(out)


def boot_image(d, fw, b2=0x60, baud=1000000, log=print, max_repair_rounds=3):
    """Reset, CPU anhalten, Image ins SRAM schreiben, pruefen/reparieren, starten.

    Fuer andere Skripte (z. B. hs_flash.py). Wirft RuntimeError statt zu starten,
    wenn das SRAM nicht exakt dem Image entspricht."""
    if len(fw) < 16 or fw[8:12] != b"KNLT":
        raise RuntimeError("Kein TLSR825x-Image (Kennung KNLT fehlt).")
    d.activate()
    d.write(0x00B2, [b2])
    d.s.baudrate = baud
    time.sleep(0.02)
    d.s.reset_input_buffer()
    cid = d.read_retry(0x007E, 2)
    if cid != b"\x62\x55":
        raise RuntimeError(f"Chip-ID {hx(cid)} statt 62 55 - Verkabelung/Versorgung pruefen.")
    base = 0x840000
    for off in range(0, len(fw), BLOCK):
        d.write(base + off, list(fw[off:off + BLOCK]))
    for rnd in range(max_repair_rounds + 1):
        back = read_chunked(d, base, len(fw))
        diff = [i for i in range(len(fw)) if back[i] != fw[i]]
        log(f"  SRAM-Pruefung {rnd + 1}: {len(diff)} abweichende Bytes")
        if not diff:
            break
        for i in diff:
            d.write(base + i, [fw[i]])
    else:
        raise RuntimeError("SRAM-Inhalt stimmt nach Reparatur nicht - nicht gestartet.")
    blocks = (len(fw) + 255) // 256
    d.write(0x060C, [blocks, blocks + 1])
    d.write(0x0602, [0x88])


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("firmware")
    ap.add_argument("--port", default="COM8")
    ap.add_argument("--act-baud", type=int, default=230400, help="Baud fuer Reset/Halt und 0xb2 setzen")
    ap.add_argument("--baud", type=int, default=1000000, help="Baud fuer Lesen/Schreiben (kalibriert: 1 Mbaud)")
    ap.add_argument("--b2", type=lambda s: int(s, 0), default=0x60, help="SWS-Speed-Register 0xb2 (kalibriert: 0x60)")
    ap.add_argument("--dry", action="store_true", help="nur ersten Block pruefen, nicht starten")
    ap.add_argument("--sha", help="erwartete SHA256 des Images (optional)")
    ap.add_argument("--repair", action="store_true", help="falsche Bytes einzeln nachschreiben; Start nur bei 0 Abweichungen")
    ap.add_argument("--diag", action="store_true", help="laden, 3x zuruecklesen, Abweichungen vergleichen, NICHT starten")
    a = ap.parse_args()

    fw = open(a.firmware, "rb").read()
    h = hashlib.sha256(fw).hexdigest().upper()
    print(f"Image {len(fw)} Bytes, SHA256 {h}")
    if a.sha and h != a.sha.upper():
        sys.exit("SHA256 passt nicht - Abbruch.")
    if len(fw) < 16 or fw[8:12] != b"KNLT":
        sys.exit("Kein TLSR825x-Image (Kennung KNLT fehlt).")

    d = SWS(a.port, a.act_baud)
    try:
        print(f"Reset + CPU anhalten (activate) bei {a.act_baud} Baud ...")
        d.activate()
        print(f"0xb2 = 0x{a.b2:02x} schreiben, dann Port auf {a.baud} Baud ...")
        d.write(0x00B2, [a.b2])
        d.s.baudrate = a.baud
        time.sleep(0.02)
        d.s.reset_input_buffer()

        try:
            cid = d.read_retry(0x007E, 2)
            print(f"Chip-ID 0x7e/0x7f: {hx(cid)}  (erwartet '62 55')")
        except IOError as e:
            print(f"Chip-ID lesen fehlgeschlagen: {e}")
            cid = b""
        if cid != b"\x62\x55":
            sys.exit("Chip-ID nicht wie erwartet - Abbruch ohne Schreiben ins SRAM.")

        base = 0x840000
        d.write(base, list(fw[:BLOCK]))
        back = d.read_retry(base, 16)
        print(f"Kopf an 0x{base:06x}: {hx(back)}  {'OK' if back == fw[:16] else 'passt nicht'}")
        if back != fw[:16]:
            sys.exit("Kopf stimmt nicht - nicht gestartet.")
        if a.dry:
            print("--dry: nicht weiter geladen, nicht gestartet.")
            return

        print(f"Schreibe {len(fw)} Bytes in {BLOCK}-Byte-Bloecken ...")
        for off in range(0, len(fw), BLOCK):
            d.write(base + off, list(fw[off:off + BLOCK]))
        if a.diag:
            reads = []
            for r in range(3):
                b = read_chunked(d, base, len(fw))
                reads.append(b)
                dd = [i for i in range(len(fw)) if b[i] != fw[i]]
                print(f"Lesung {r + 1}: {len(dd)} Abweichungen: {' '.join(f'{i:03x}' for i in dd)}")
            print("--diag: nicht gestartet.")
            return
        back = read_chunked(d, base, len(fw))
        diff = [i for i in range(len(fw)) if back[i] != fw[i]]
        print(f"Abweichende Bytes: {len(diff)}")
        if diff and a.repair:
            for i in diff:
                d.write(base + i, [fw[i]])
            back = read_chunked(d, base, len(fw))
            diff = [i for i in range(len(fw)) if back[i] != fw[i]]
            print(f"Abweichende Bytes nach Reparatur: {len(diff)}")
        if diff:
            for i in diff[:20]:
                print(f"  +0x{i:04x}: soll {fw[i]:02x} ist {back[i]:02x}")
            sys.exit("Image stimmt nicht - NICHT gestartet.")

        blocks = (len(fw) + 255) // 256
        d.write(0x060C, [blocks, blocks + 1])
        print(f"0x60c zurueck: {hx(d.read_retry(0x060C, 2))}  (erwartet {blocks:02x} {blocks + 1:02x})")
        d.write(0x0602, [0x88])
        print("Gestartet (0x602 = 0x88).")
    finally:
        d.close()


if __name__ == "__main__":
    main()
