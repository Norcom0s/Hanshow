# Hanshow Nebular 350R-N – eigene Firmware

Ziel: stromsparende eigene Firmware für das Hanshow Nebular 350R-N (Schwarz/Weiß/Rot, 184 × 384) mit Home-Assistant-Anbindung über BLE.

## Hardware (Stand 2026-12-13)

- MCU: Aufdruck „Hanshow HS9118“, intern Telink TLSR825x (Chip-ID 0x5562), 512 KB Flash
- Debug-Pads: NRST, TX, RX, SWS, VCC, GND
- Display-Controller: UC81xx-artig (BUSY low = beschäftigt), 184 × 384, Software-SPI mit 3-Draht-Lesen über SDA
- Platine: Aufdruck HSEL4_03_50M_32, Testpunkte für alle Display-Signale auf der Rückseite

| Signal | Pin |
| --- | --- |
| EPD RESET | PD4 |
| EPD DC | PD7 |
| EPD BUSY | PA1 |
| EPD CS | PB4 |
| EPD CLK | PB5 |
| EPD MOSI | PB6 |
| EPD-Versorgung (low = an) | PC5 |
| LED rot / grün (low = an) | PD2 / PD3 |
| UART TX (TX-Pad) | PB1 |

Pinbelegung übernommen aus [niruvibes/nebular-rs](https://github.com/niruvibes/nebular-rs) (MIT), Hardware-Revision E3HG.

## Ergebnisse 2026-12-13

- Displaytest v2 (`firmware/displaytest/src/main.c`) zeigt Schwarz/Rot/Weiß korrekt an.
- Ablauf: HW-Reset, `0x04` PON (148 ms), `0x10` S/W-Ebene (1 = weiß), `0x13` Rot-Ebene (1 = rot), `0x12` Refresh (19,1 s), `0x02` POF, `0x07 0xA5` Deep Sleep. Keine weiteren Init-Register nötig.
- Die SSD1685-Variante (`main_v1_ssd.c`, Pins aus nebular-rs) funktioniert auf diesem Board nicht.
- Versorgung: Der 3,3-V-Ausgang des FT232R reicht nicht für den Bildaufbau (Brownout). Das Schild braucht Batterie oder ein eigenes 3-V-Netzteil.
- RAM-Boot klappt zuverlässig nur mit dem SWS-Timing aus Max' Reader (230400 Baud zum Anhalten, 0xB2 = 0x60, danach 1 Mbaud) plus Zurücklesen und Nachschreiben einzelner Bytes. `tools/ram_boot.py` (460800-Kodierung aus nebular-rs) hat hier nicht funktioniert.

## Schritt 1: Display-Test (`firmware/displaytest`)

Läuft nur im SRAM, schreibt nichts in den Flash. Zeichnet drei Querbalken (schwarz, rot, weiß) mit einem weißen Quadrat am Ursprung.
LED: rot = läuft, grün = fertig, rot blinkend = Fehler.

Bauen (Telink tc32-Toolchain, z. B. aus [ATC_TLSR_Paper](https://github.com/atc1441/ATC_TLSR_Paper)):

```
make -C firmware/displaytest TC32=/pfad/zu/tc32/bin/tc32-elf-
```

Starten über SWS (Windows, FT232R an COM8: TXD über 1k an SWS, RXD an SWS, RTS an NRST, GND; Versorgung aus Batterie/eigenem 3-V-Netzteil):

```
cd tools
py ram_boot_sws.py ../firmware/displaytest/build/displaytest.bin --repair
py sws_peek.py 0x84F800 0x60 --set-speed     # Diagnoseblock nach dem Lauf lesen
```

`tools/sws.py` ist Max' kalibrierter SWS-Reader. `tools/ram_boot.py` ist die ältere 460800-Variante, die auf diesem Aufbau nicht funktioniert hat.

## Schritt 2: Eigene Firmware im Flash (`firmware/hsfw`)

Erste echte Firmware: startet aus dem Flash, zeichnet ein Bild aus einem Framebuffer
und legt sich danach in den Deep Sleep.

- Bild: rote Kopfzeile, Firmware-Version, Bildzähler, Batteriespannung, Startgrund,
  letzte Refresh-Dauer, nächstes Bild. Rotes Quadrat unten rechts als Orientierungsmarke.
- Ablauf: Einschalten → Bild → Display aus (PC5 hoch) → Deep Sleep. Der Timer weckt
  alle `UPDATE_S` Sekunden (Standard 600). Ein einzelner Deep Sleep darf beim TLSR825x
  höchstens ~268 s dauern, daher schläft die Firmware in Abschnitten von ≤ 240 s und
  ist zwischendurch nur wenige ms wach.
- Während des 19-s-Refreshs schläft die CPU im Suspend und wacht über BUSY (PA1) auf.
- Im Deep Sleep halten die analogen Pull-Widerstände die Display-Versorgung aus und die
  Display-Leitungen auf low.
- Zustand über den Deep Sleep (Zähler usw.) in den analogen Registern 0x35–0x39.
- Batterie < 2,1 V: kein Refresh mehr.
- Basis: Telink-B85-SDK aus [ATC_TLSR_Paper](https://github.com/atc1441/ATC_TLSR_Paper)
  (Treiber, `cpu_sleep_wakeup` aus `liblt_8258.a`, Startup `cstartup_825x.S`).
  `src/boot.link` ist dessen Linkerskript ohne die 32-KB-Retention-Lücke.

Varianten:

| Datei | Zweck |
| --- | --- |
| `build/hsfw.bin` | Flash-Image (startet aus dem Flash) |
| `build/hsfw_ram.bin` | Gleiche Firmware komplett im SRAM, zum Test per RAM-Boot ohne Flash-Schreiben. Nach dem ersten Deep Sleep wacht sie nicht wieder auf (Flash leer). |

Bauen (Linux, Toolchain und SDK werden nach `sdk/` geholt):

```
tools/get_sdk.sh
make -C firmware/hsfw            # Flash-Image
make -C firmware/hsfw ram        # RAM-Testvariante
make -C firmware/hsfw UPDATE_S=60   # z. B. jede Minute ein neues Bild
make -C firmware/hsfw FLIP_X=1      # falls das Bild gespiegelt erscheint (auch FLIP_Y)
make -C firmware/flasher
```

### Flashen über SWS (`tools/hs_flash.py`, `firmware/flasher`)

Der Flasher läuft per RAM-Boot im SRAM. Das PC-Skript legt je 4 KB in einen SRAM-Puffer,
der Flasher prüft jeden 256-Byte-Block per CRC32 (falsche Bytes werden nachgeschickt),
löscht den Sektor, programmiert, liest zurück. Zum Schluss wird die CRC32 über den
ganzen Flash-Bereich verglichen, dann Reset.

```
cd tools
py hs_flash.py ..\firmware\hsfw\build\hsfw.bin            # Probelauf: nur Flash-ID lesen
py hs_flash.py ..\firmware\hsfw\build\hsfw.bin --write    # wirklich schreiben
```

`tools/test_hs_flash.py` testet das PC-Protokoll gegen einen simulierten Chip mit Bitfehlern.

## Lizenz-Hinweise

`startup.S`, `link.ld`, `tlsr825x.h` sowie Ablauf/Kodierung in `ram_boot.py` basieren auf nebular-rs (MIT), siehe `THIRD_PARTY_LICENSE_nebular-rs.txt`. Die Flash-Routinen im Flasher folgen `flash_store.c` aus nebular-rs.

`firmware/hsfw/src/boot.link` stammt aus dem Telink-SDK (Reorganisation pvvx) in ATC_TLSR_Paper. Der Font in `font.h` ist aus DejaVu Sans Mono Bold erzeugt (Bitstream-Vera-Lizenz).
