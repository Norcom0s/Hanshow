"""Konstanten fuer die Hanshow-ESL-Integration (eigene Firmware hsble)."""

DOMAIN = "hanshow_ble"

COMPANY_ID = 0xFFFF
UUID_INFO = "4853b350-0002-4e42-8b9c-35305245534c"
UUID_CTRL = "4853b350-0003-4e42-8b9c-35305245534c"

WIDTH = 384
HEIGHT = 184
COL_BYTES = 23
ROWS = 384
PLANE = COL_BYTES * ROWS

CMD_BEGIN = 0x01
CMD_DATA = 0x02
CMD_END = 0x03
CMD_REDRAW = 0x04
CMD_REBOOT = 0x05

STATUS_TEXT = {
    0: "ok",
    1: "Parameter falsch",
    2: "Offset falsch",
    3: "CRC falsch",
    4: "falscher Zustand",
    5: "Batterie zu schwach",
    6: "Display beschaeftigt",
    7: "kein Bild gespeichert",
}

FLAG_VALID = 0x01
FLAG_BUSY = 0x02
FLAG_LOW_BATTERY = 0x04
FLAG_REFRESH_FAIL = 0x08

SIGNAL_UPDATE = f"{DOMAIN}_update_{{}}"
