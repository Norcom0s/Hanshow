# hsble: Bluetooth-Protokoll

Firmware fuer Hanshow Nebular 350R-N (TLSR825x, 384 x 184, Schwarz/Weiss/Rot).
Ziel: so wenig Strom wie moeglich. Das Schild schlaeft (Deep Sleep mit
32-KB-RAM-Retention) und wacht nur fuer die BLE-Werbung kurz auf.

## Werbung (alle 2 s, verbindbar)

| AD-Typ | Inhalt |
|---|---|
| 0x01 Flags | 0x06 |
| 0x09 Name | `HS350-XXXXXX` (untere 3 MAC-Bytes, hex) |
| 0xFF Herstellerdaten | Firma `0xFFFF`, dann 8 Byte (Little Endian): |

| Byte | Feld |
|---|---|
| 0 | Protokollversion (1) |
| 1-2 | Batteriespannung in mV |
| 3-6 | ID des gespeicherten/angezeigten Bildes (0 = keins) |
| 7 | Flags: 0x01 Bild gespeichert, 0x02 Refresh laeuft, 0x04 Batterie schwach (<2,4 V), 0x08 letzter Refresh fehlgeschlagen |

Der Name steht zusaetzlich in der Scan-Antwort. Die Batterie wird alle 30 min
gemessen. Home Assistant kann allein aus der Werbung (passiv) Batterie und
Bild-ID lesen und muss sich nur verbinden, wenn ein neues Bild ansteht.

## GATT

Bilddienst `4853b350-0001-4e42-8b9c-35305245534c`

| Merkmal | UUID | Eigenschaften |
|---|---|---|
| Info | `4853b350-0002-4e42-8b9c-35305245534c` | Lesen, 16 Byte |
| Steuerung | `4853b350-0003-4e42-8b9c-35305245534c` | Schreiben (mit/ohne Antwort), Notify |

Info (Little Endian): Protokoll u8, Firmware u16 (0x0002 = 0.2), Breite u16 (384),
Hoehe u16 (184), Farben u8 (3), Formate u8 (Bit 0 = Rohformat), VBAT mV u16,
Bild-ID u32, Flags u8.

Telink-OTA-Dienst `00010203-0405-0607-0809-0a0b0c0d1912`, Merkmal `...2b12`
(Standardprotokoll von Telink, z. B. `tools/hs_ble.py ota`).

### Befehle auf "Steuerung"

Antworten kommen als Notify `[befehl, status, ...]`. Status: 0 ok, 1 Parameter,
2 Offset, 3 CRC, 4 Zustand, 5 Batterie zu schwach, 6 Display beschaeftigt,
7 kein Bild gespeichert.

| Befehl | Daten | Antwort |
|---|---|---|
| 0x01 BEGIN | u32 Bild-ID, u32 Laenge (17664), u8 Format (0) | `01 st mtu_lo mtu_hi` |
| 0x02 DATA | u32 Offset, Daten | nur bei Fehler: `02 02 u32 erwarteter_offset` |
| 0x03 END | u32 CRC32 (zlib) ueber alle Daten | `03 st` (bei CRC-Fehler + u32 berechnete CRC) |
| 0x04 REDRAW | - | `04 st` |
| 0x05 REBOOT | - | `05 st` |

Ablauf: BEGIN, DATA-Pakete lueckenlos ab Offset 0 (beliebige Groesse bis MTU-3-5),
END. Nach erfolgreichem END (oder REDRAW) trennt das Schild nach 0,3 s die
Verbindung und zeichnet das Bild (~20 s, Flag 0x02 in der Werbung). Danach
steht die neue Bild-ID in der Werbung. Ohne Befehle trennt das Schild eine
Verbindung nach 30 s.

### Bildformat 0 (roh)

Zwei Ebenen zu je 23 x 384 = 8832 Byte, erst Schwarz/Weiss, dann Rot (zusammen 17664).
Im Querformat (x 0..383 von links, y 0..183 von oben) liegt Pixel (x, y) in
Byte `x * 23 + y / 8`, Bit `0x80 >> (y % 8)`.

| Farbe | S/W-Ebene | Rot-Ebene |
|---|---|---|
| Weiss | 1 | 0 |
| Schwarz | 0 | 0 |
| Rot | 1 | 1 |

`tools/hs_ble.py` enthaelt die Umrechnung aus einem beliebigen Bild (PIL).

## Flash-Aufteilung (512 KB)

| Adresse | Inhalt |
|---|---|
| 0x00000 | Firmware Slot A (max. 128 KB) |
| 0x20000 | Firmware Slot B fuer OTA |
| 0x40000 | Bildkopf (Magic "HSIM", ID, Laenge, CRC, Format) |
| 0x41000 | Bilddaten (5 Sektoren) |
| 0x76000 | MAC-Adresse (beim ersten Start zufaellig, Praefix A4:C1:38) |
