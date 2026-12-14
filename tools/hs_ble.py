#!/usr/bin/env python3
"""Bluetooth-Werkzeug fuer die eigene Hanshow-350R-N-Firmware (hsble).

Laeuft auf jedem Rechner mit Bluetooth (Windows, Linux, macOS), braucht
   pip install bleak pillow

Beispiele:
  py hs_ble.py scan                          # Schilder in der Naehe auflisten
  py hs_ble.py info HS350-1A2B3C             # Info-Merkmal lesen
  py hs_ble.py send HS350-1A2B3C bild.png    # Bild schicken (wird auf 384x184 skaliert)
  py hs_ble.py send HS350-1A2B3C --test      # eingebautes Testbild
  py hs_ble.py redraw HS350-1A2B3C           # gespeichertes Bild neu zeichnen
  py hs_ble.py ota HS350-1A2B3C hsble.bin    # Firmware ueber Bluetooth aktualisieren

Statt des Namens geht auch die MAC-Adresse. Protokoll: firmware/hsble/PROTOCOL.md
"""
import argparse
import asyncio
import struct
import sys
import time
import zlib

from bleak import BleakClient, BleakScanner

COMPANY_ID = 0xFFFF
UUID_SVC = "4853b350-0001-4e42-8b9c-35305245534c"
UUID_INFO = "4853b350-0002-4e42-8b9c-35305245534c"
UUID_CTRL = "4853b350-0003-4e42-8b9c-35305245534c"
UUID_OTA = "00010203-0405-0607-0809-0a0b0c0d2b12"

W, H = 384, 184
COL_BYTES, ROWS = 23, 384
PLANE = COL_BYTES * ROWS

CMD_BEGIN, CMD_DATA, CMD_END, CMD_REDRAW, CMD_REBOOT = 1, 2, 3, 4, 5
STATUS = {0: "ok", 1: "Parameter falsch", 2: "Offset falsch", 3: "CRC falsch", 4: "falscher Zustand",
          5: "Batterie zu schwach", 6: "Display beschaeftigt", 7: "kein Bild gespeichert"}
FLAGS = {1: "Bild gespeichert", 2: "Refresh laeuft", 4: "Batterie schwach", 8: "letzter Refresh fehlgeschlagen"}


def flag_text(f):
    return ", ".join(t for b, t in FLAGS.items() if f & b) or "-"


def parse_adv(mfr):
    p = mfr.get(COMPANY_ID)
    if not p or len(p) < 8 or p[0] != 1:
        return None
    mv, img_id, flags = struct.unpack_from("<HIB", p, 1)
    return {"vbat_mv": mv, "image_id": img_id, "flags": flags}


async def find(target, timeout=30.0):
    """Sucht das Schild per Name oder MAC und liefert (BLEDevice, Werbedaten)."""
    t = target.upper()
    found = {}

    def cb(dev, adv):
        names = {(adv.local_name or "").upper(), (dev.name or "").upper()}
        if t in names or dev.address.upper() == t:
            # Werbung mit Herstellerdaten bevorzugen (Windows meldet Scan-Antworten getrennt)
            if "d" not in found or parse_adv(adv.manufacturer_data):
                found["d"] = (dev, adv)

    async with BleakScanner(cb):
        end = time.monotonic() + timeout
        while "d" not in found and time.monotonic() < end:
            await asyncio.sleep(0.2)
    if "d" not in found:
        sys.exit(f"{target} nicht gefunden (Werbung alle 2 s, Schild in Reichweite?)")
    return found["d"]


async def cmd_scan(args):
    seen = {}

    def cb(dev, adv):
        st = parse_adv(adv.manufacturer_data)
        name = adv.local_name or dev.name or ""
        if st is None and not name.startswith("HS350-"):
            return
        if dev.address not in seen:
            print(f"{name:14} {dev.address}  RSSI {adv.rssi:4}  "
                  + (f"{st['vbat_mv']} mV  Bild 0x{st['image_id']:08x}  {flag_text(st['flags'])}" if st else ""))
        seen[dev.address] = 1

    async with BleakScanner(cb):
        await asyncio.sleep(args.time)
    if not seen:
        print("Keine Schilder gefunden.")


class Tag:
    def __init__(self, client):
        self.c = client
        self.q = asyncio.Queue()

    async def start(self):
        await self.c.start_notify(UUID_CTRL, lambda _, d: self.q.put_nowait(bytes(d)))

    async def reply(self, cmd, timeout=10.0):
        while True:
            d = await asyncio.wait_for(self.q.get(), timeout)
            if d[0] == cmd:
                return d

    async def info(self):
        d = await self.c.read_gatt_char(UUID_INFO)
        proto, fw, w, h, colors, fmts, mv, img_id, flags = struct.unpack("<BHHHBBHIB", d[:16])
        return dict(proto=proto, fw=f"{fw >> 8}.{fw & 0xff}", width=w, height=h, colors=colors,
                    formats=fmts, vbat_mv=mv, image_id=img_id, flags=flags)


def image_to_planes(img):
    """PIL-Bild -> (sw_ebene, rot_ebene) im Controller-Format."""
    from PIL import Image
    img = img.convert("RGB")
    if img.size != (W, H):
        img.thumbnail((W, H))
        bg = Image.new("RGB", (W, H), "white")
        bg.paste(img, ((W - img.width) // 2, (H - img.height) // 2))
        img = bg
    pal = Image.new("P", (1, 1))
    pal.putpalette([255, 255, 255, 0, 0, 0, 255, 0, 0] + [0, 0, 0] * 253)
    q = img.quantize(palette=pal, dither=Image.Dither.FLOYDSTEINBERG)
    px = q.load()
    bw = bytearray(b"\xff" * PLANE)
    red = bytearray(PLANE)
    for x in range(W):
        for y in range(H):
            c = px[x, y]
            idx = x * COL_BYTES + (y >> 3)
            bit = 0x80 >> (y & 7)
            if c == 1:          # schwarz
                bw[idx] &= ~bit
            elif c == 2:        # rot
                red[idx] |= bit
    return bytes(bw), bytes(red)


def test_image():
    from PIL import Image, ImageDraw
    img = Image.new("RGB", (W, H), "white")
    d = ImageDraw.Draw(img)
    d.rectangle([0, 0, W - 1, 40], fill="red")
    d.text((10, 12), "Bluetooth-Test", fill="white")
    d.text((10, 60), time.strftime("Gesendet %d.%m.%Y %H:%M:%S"), fill="black")
    for i in range(12):
        d.rectangle([10 + i * 30, 100, 30 + i * 30, 170], fill=("black", "red", "white")[i % 3], outline="black")
    d.rectangle([0, 0, W - 1, H - 1], outline="black")
    return img


async def connect(target):
    dev, adv = await find(target)
    st = parse_adv(adv.manufacturer_data)
    if st:
        print(f"Gefunden: {dev.address}, {st['vbat_mv']} mV, Bild 0x{st['image_id']:08x}, {flag_text(st['flags'])}")
    client = BleakClient(dev, timeout=20.0)
    await client.connect()
    return client


async def cmd_info(args):
    async with await connect(args.target) as c:
        info = await Tag(c).info()
        for k, v in info.items():
            print(f"  {k:9} {v if k != 'flags' else flag_text(v)}")


async def cmd_send(args):
    from PIL import Image
    img = test_image() if args.test else Image.open(args.image)
    bw, red = image_to_planes(img)
    data = bw + red
    crc = zlib.crc32(data)
    img_id = args.id if args.id is not None else crc
    async with await connect(args.target) as c:
        tag = Tag(c)
        await tag.start()
        t0 = time.monotonic()
        await c.write_gatt_char(UUID_CTRL, struct.pack("<BIIB", CMD_BEGIN, img_id, len(data), 0), response=True)
        try:
            r = await tag.reply(CMD_BEGIN, timeout=5)
        except asyncio.TimeoutError:
            print("Warnung: keine Antwort auf BEGIN per Notify, sende trotzdem")
            r = bytes([CMD_BEGIN, 0])
        if r[1] != 0:
            sys.exit(f"BEGIN abgelehnt: {STATUS.get(r[1], r[1])}")
        mtu = r[2] | (r[3] << 8) if len(r) >= 4 else 23
        chunk = max(16, min(mtu, c.mtu_size) - 3 - 5)
        print(f"Sende {len(data)} Byte in Stuecken zu {chunk} Byte (MTU {mtu})")
        off = 0
        n = 0
        while off < len(data):
            part = data[off:off + chunk]
            n += 1
            # jede 8. Schreibung mit Antwort, damit sich nichts aufstaut
            await c.write_gatt_char(UUID_CTRL, struct.pack("<BI", CMD_DATA, off) + part, response=(n % 8 == 0))
            off += len(part)
            while not tag.q.empty():
                d = tag.q.get_nowait()
                if d[0] == CMD_DATA and d[1] == 2:
                    off = struct.unpack_from("<I", d, 2)[0]
                    print(f"  Schild erwartet Offset {off}, sende ab dort neu")
        await c.write_gatt_char(UUID_CTRL, struct.pack("<BI", CMD_END, crc), response=True)
        try:
            r = await tag.reply(CMD_END, timeout=10)
        except asyncio.TimeoutError:
            sys.exit("Keine Antwort auf END. Mit 'scan' pruefen, ob die Bild-ID uebernommen wurde.")
        dt = time.monotonic() - t0
        if r[1] != 0:
            sys.exit(f"END: {STATUS.get(r[1], r[1])} {r[2:].hex()}")
        print(f"Bild 0x{img_id:08x} uebertragen in {dt:.1f} s. Das Schild trennt jetzt und zeichnet (~20 s).")


async def simple(args, cmd):
    async with await connect(args.target) as c:
        tag = Tag(c)
        await tag.start()
        await c.write_gatt_char(UUID_CTRL, bytes([cmd]), response=True)
        r = await tag.reply(cmd)
        print(STATUS.get(r[1], r[1]))


def crc16(data):
    crc = 0xFFFF
    for b in data:
        for _ in range(8):
            crc = (crc >> 1) ^ (0xA001 if (crc ^ b) & 1 else 0)
            b >>= 1
    return crc


async def cmd_ota(args):
    fw = open(args.firmware, "rb").read()
    if fw[8:12] != b"KNLT":
        sys.exit("Keine Telink-Firmware (Kennung KNLT fehlt)")
    if len(fw) % 16:
        fw += b"\xff" * (16 - len(fw) % 16)
    blocks = len(fw) // 16
    async with await connect(args.target) as c:
        props = c.services.get_characteristic(UUID_OTA).properties
        with_rsp = "write" in props and args.burst == 1
        print(f"OTA: {len(fw)} Byte, {blocks} Pakete, "
              + ("Schreiben mit Antwort" if with_rsp else f"Takt per Lesen alle {args.burst} Pakete"))
        count = [0]

        async def send(data):
            # Flusskontrolle: eine verlorene oder vertauschte Nummer bricht das
            # Telink-OTA ab (Schild loescht Slot B und startet neu). Firmware
            # bis 0.6 bricht das Update ausserdem nach 30 s ab (dann --burst 16).
            count[0] += 1
            await c.write_gatt_char(UUID_OTA, data, response=with_rsp)
            if not with_rsp and count[0] % args.burst == 0:
                await c.read_gatt_char(UUID_OTA)

        await send(struct.pack("<H", 0xff01))
        await asyncio.sleep(0.3)
        t0 = time.monotonic()
        for i in range(blocks):
            p = struct.pack("<H", i) + fw[i * 16:(i + 1) * 16]
            p += struct.pack("<H", crc16(p))
            await send(p)
            if i % 256 == 0:
                print(f"  {i * 100 // blocks:3d} %", flush=True)
        last = blocks - 1
        try:
            # das Schild startet direkt danach neu, eine Antwort kommt evtl. nicht mehr
            await c.write_gatt_char(UUID_OTA, struct.pack("<HHH", 0xff02, last, ~last & 0xffff), response=False)
            await asyncio.sleep(2)
        except Exception as e:
            print(f"(Verbindung beim Abschluss getrennt: {e})")
        print(f"Fertig in {time.monotonic() - t0:.0f} s. Das Schild startet mit der neuen Firmware neu.")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("scan")
    p.add_argument("--time", type=float, default=8)
    for name in ("info", "redraw", "reboot"):
        sub.add_parser(name).add_argument("target")
    p = sub.add_parser("send")
    p.add_argument("target")
    p.add_argument("image", nargs="?")
    p.add_argument("--test", action="store_true")
    p.add_argument("--id", type=lambda s: int(s, 0))
    p = sub.add_parser("ota")
    p.add_argument("target")
    p.add_argument("firmware")
    p.add_argument("--burst", type=int, default=1, help="Pakete je Taktpruefung (1 = jedes Paket)")
    args = ap.parse_args()
    if args.cmd == "send" and not (args.test or args.image):
        ap.error("Bild oder --test angeben")
    run = {"scan": cmd_scan, "info": cmd_info, "send": cmd_send, "ota": cmd_ota,
           "redraw": lambda a: simple(a, CMD_REDRAW), "reboot": lambda a: simple(a, CMD_REBOOT)}[args.cmd]
    asyncio.run(run(args))


if __name__ == "__main__":
    main()
