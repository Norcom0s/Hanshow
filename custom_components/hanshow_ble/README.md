# Hanshow ESL – Home-Assistant-Integration

Für Hanshow Nebular 350R-N mit der eigenen Firmware `hsble` (ab 0.5). Das Schild
wird automatisch per Bluetooth erkannt, auch über ESPHome-Bluetooth-Proxys.

## Installation (Terminal & SSH)

Im Add-on „Terminal & SSH“ einfügen:

```sh
cd /tmp && rm -rf hs && mkdir hs && cd hs && \
wget -qO- https://codeload.github.com/Norcom0s/Hanshow/tar.gz/refs/heads/claude/project-thread-a3u6j7 | tar xz && \
mkdir -p /config/custom_components && rm -rf /config/custom_components/hanshow_ble && \
cp -r */custom_components/hanshow_ble /config/custom_components/ && echo fertig
```

Danach Home Assistant neu starten. Das Schild erscheint unter
*Einstellungen → Geräte & Dienste* als „Entdeckt“ (Name `HS350-XXXXXX`).

## Entitäten

| Entität | Inhalt |
|---|---|
| Batterie | Prozent (2,2 V = 0 %, 3,0 V = 100 %) |
| Batteriespannung | V (Diagnose) |
| Status | Bereit / Zeichnet / Kein Bild / Fehler beim Zeichnen / Batterie schwach |
| Letztes Bild | Zeitpunkt des letzten erfolgreichen Sendens |
| Bild-ID | CRC32 des angezeigten Bildes (Diagnose) |
| Signalstärke | RSSI (Diagnose, standardmäßig aus) |
| Vorschau | Bild-Entität mit dem zuletzt gezeichneten Bild |

## Aktion `hanshow_ble.drawcustom`

Zeichnet eine Liste von Elementen und schickt das Ergebnis an das Schild. Ist das
Bild identisch mit dem angezeigten (gleiche Bild-ID in der Werbung), wird **nicht**
gesendet. Das spart Batterie, deshalb kann eine Automation ruhig oft laufen.

```yaml
action: hanshow_ble.drawcustom
data:
  device_id: <Gerät auswählen>
  rotate: 0            # 0/180 Querformat 384x184, 90/270 Hochformat 184x384
  background: white
  payload:
    - type: rectangle
      x_start: 0
      y_start: 0
      x_end: 383
      y_end: 36
      fill: red
      outline: red
    - type: text
      value: "{{ now().strftime('%d.%m.%Y %H:%M') }}"
      x: 8
      'y': 4
      size: 26
      color: white
      font: bold
    - type: text
      value: "Wohnzimmer {{ states('sensor.wohnzimmer_temperatur') }} °C"
      x: 8
      'y': 50
      size: 24
```

Elemente (Farben: `white`, `black`, `red`):

| type | Felder |
|---|---|
| `text` | `value`, `x`, `y`, `size` (20), `color`, `font` (`regular`, `bold` oder TTF-Pfad), `anchor` (`la`), `align`, `max_width` (Zeilenumbruch), `spacing` |
| `rectangle` | `x_start`, `y_start`, `x_end`, `y_end`, `fill`, `outline`, `width` |
| `line` | `x_start`, `y_start`, `x_end`, `y_end`, `color`, `width` |
| `circle` | `x`, `y`, `radius`, `fill`, `outline`, `width` |
| `progress_bar` | `x_start`, `y_start`, `x_end`, `y_end`, `progress` (0–100), `fill`, `outline` |
| `image` | `url` oder `path` (in `allowlist_external_dirs`), `x`, `y`, `width`, `height`, `fit` (`contain`/`stretch`), `dither` (true) |

Jedes Element kann `visible: false` haben. Weitere Felder: `dither` (ganzes Bild),
`force` (auch bei gleichem Bild senden), `dry_run` (nur Vorschau).

Weitere Aktionen: `hanshow_ble.redraw` (gespeichertes Bild neu zeichnen),
`hanshow_ble.reboot`.

## Beispiel: Kalender

```yaml
alias: Hanshow Kalender
triggers:
  - trigger: time_pattern
    minutes: "/15"
actions:
  - action: calendar.get_events
    target:
      entity_id: calendar.familie
    data:
      duration:
        hours: 24
    response_variable: kal
  - action: hanshow_ble.drawcustom
    data:
      device_id: <Gerät>
      payload: >-
        {% set ev = kal['calendar.familie'].events[:5] %}
        [{"type": "rectangle", "x_start": 0, "y_start": 0, "x_end": 383, "y_end": 34, "fill": "red", "outline": "red"},
         {"type": "text", "value": "Termine {{ now().strftime('%d.%m.') }}", "x": 8, "y": 4, "size": 24, "color": "white", "font": "bold"}
         {% for e in ev %},
         {"type": "text", "value": {{ ((as_datetime(e.start).strftime('%H:%M') if 'T' in e.start else 'ganzt.') ~ '  ' ~ e.summary) | tojson }},
          "x": 8, "y": {{ 42 + loop.index0 * 28 }}, "size": 20}
         {% endfor %}]
```

Das Display braucht für einen Wechsel etwa 20 s und Strom aus der Batterie. Häufiger
als alle 15 Minuten neu zu zeichnen lohnt sich meist nicht. Unveränderte Bilder
kosten nichts.
