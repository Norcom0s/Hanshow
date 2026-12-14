#!/usr/bin/env python3
"""Prueft nach dem Linken die RAM-Aufteilung einer TLSR825x-Firmware.

- Retention-Daten und RAM-Code muessen in den unteren 32 KB liegen
  (nur die ueberleben den Deep Sleep mit Retention).
- .bss darf nicht in den Stack (Ende des 64-KB-SRAM) laufen.
Aufruf: check_ram.py <tc32-elf-nm> <firmware.elf>
"""
import subprocess
import sys

RAM_START = 0x840000
RET_LIMIT = RAM_START + 0x8000
RAM_END = RAM_START + 0x10000
STACK_RESERVE = 0x1000

nm, elf = sys.argv[1], sys.argv[2]
syms = {}
for line in subprocess.run([nm, elf], capture_output=True, text=True, check=True).stdout.splitlines():
    parts = line.split()
    if len(parts) == 3:
        syms[parts[2]] = int(parts[0], 16)

ret_end = syms["_retention_data_end_"]
bss_end = max(syms["_end_bss_"], syms.get("_end_noinit_", 0))
print(f"RAM: Retention bis 0x{ret_end:06x} ({(ret_end - RAM_START) / 1024:.1f} KB von 32 KB), "
      f".bss bis 0x{bss_end:06x} ({(bss_end - RAM_START) / 1024:.1f} KB von 64 KB)")
ok = True
if ret_end > RET_LIMIT:
    print("FEHLER: Retention-Bereich groesser als 32 KB")
    ok = False
if bss_end > RAM_END - STACK_RESERVE:
    print(f"FEHLER: .bss laesst weniger als {STACK_RESERVE} Byte fuer den Stack")
    ok = False
sys.exit(0 if ok else 1)
