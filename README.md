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

## Lizenz-Hinweise

`startup.S`, `link.ld`, `tlsr825x.h` sowie Ablauf/Kodierung in `ram_boot.py` basieren auf nebular-rs (MIT), siehe `THIRD_PARTY_LICENSE_nebular-rs.txt`.
