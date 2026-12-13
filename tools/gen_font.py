"""Erzeugt firmware/hsfw/src/font.h: monospace Bitmap-Font aus DejaVu Sans Mono Bold.

DejaVu-Fonts: Bitstream-Vera-Lizenz (frei verwendbar, auch eingebettet).
Aufruf: python3 tools/gen_font.py [/pfad/DejaVuSansMono-Bold.ttf] [Groesse]
"""
import sys

from PIL import Image, ImageDraw, ImageFont

TTF = sys.argv[1] if len(sys.argv) > 1 else "/usr/share/fonts/truetype/dejavu/DejaVuSansMono-Bold.ttf"
SIZE = int(sys.argv[2]) if len(sys.argv) > 2 else 18
CHARS = [chr(c) for c in range(0x20, 0x7F)] + list("ÄÖÜäöüß°")

font = ImageFont.truetype(TTF, SIZE)
ascent, descent = font.getmetrics()
W = font.getbbox("M")[2]
H = ascent + descent
assert W <= 16, W


def glyph(ch):
    img = Image.new("1", (W, H), 0)
    ImageDraw.Draw(img).text((0, 0), ch, font=font, fill=1)
    rows = []
    for y in range(H):
        v = 0
        for x in range(W):
            if img.getpixel((x, y)):
                v |= 0x8000 >> x
        rows.append(v)
    return rows


out = [
    "/* Automatisch erzeugt mit tools/gen_font.py aus DejaVu Sans Mono Bold "
    f"{SIZE}px (Bitstream-Vera-Lizenz). Nicht von Hand aendern. */",
    "#pragma once",
    "#include <stdint.h>",
    f"#define FONT_W {W}",
    f"#define FONT_H {H}",
    f"#define FONT_COUNT {len(CHARS)}",
    "/* Zeichen 0..94 = ASCII 0x20..0x7E, danach: " + " ".join(f"{i + 95}={c!r}" for i, c in enumerate(CHARS[95:])) + " */",
    "static const uint16_t font_bits[FONT_COUNT][FONT_H] = {",
]
for ch in CHARS:
    out.append("    {" + ",".join(f"0x{r:04x}" for r in glyph(ch)) + "},  /* " + (ch if ch not in "\\*/" else "?") + " */")
out.append("};")
open("firmware/hsfw/src/font.h", "w", encoding="utf-8").write("\n".join(out) + "\n")
print(f"font.h: {len(CHARS)} Zeichen, {W}x{H}")
