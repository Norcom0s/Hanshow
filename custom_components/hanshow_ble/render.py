"""Zeichnet Bilder fuer das 3-Farben-Display (weiss, schwarz, rot).

Eine Zeichenliste (payload) besteht aus Elementen wie
  {"type": "text", "value": "Hallo", "x": 10, "y": 10, "size": 30, "color": "red"}
Koordinaten beziehen sich auf die Leinwand nach dem Drehen (Querformat 384 x 184,
Hochformat bei rotate 90/270: 184 x 384).
"""
from __future__ import annotations

import io
import logging
import os
from typing import Any

from PIL import Image, ImageDraw, ImageFont

from .const import COL_BYTES, HEIGHT, PLANE, WIDTH

_LOGGER = logging.getLogger(__name__)

WHITE = (255, 255, 255)
BLACK = (0, 0, 0)
RED = (255, 0, 0)

COLORS = {
    "white": WHITE, "weiss": WHITE, "w": WHITE,
    "black": BLACK, "schwarz": BLACK, "b": BLACK,
    "red": RED, "rot": RED, "r": RED, "accent": RED,
}

_PALETTE = Image.new("P", (1, 1))
_PALETTE.putpalette(list(WHITE + BLACK + RED) + [0, 0, 0] * 253)


def color(value: Any, default=BLACK):
    if value is None:
        return default
    if isinstance(value, (list, tuple)):
        return tuple(value)
    key = str(value).strip().lower()
    if key in ("", "none", "transparent"):
        return None
    if key not in COLORS:
        raise ValueError(f"unbekannte Farbe: {value}")
    return COLORS[key]


def canvas_size(rotate: int) -> tuple[int, int]:
    return (HEIGHT, WIDTH) if rotate in (90, 270) else (WIDTH, HEIGHT)


FONT_DIR = os.path.join(os.path.dirname(__file__), "fonts")
FONTS = {
    None: "DejaVuSans.ttf", "": "DejaVuSans.ttf", "regular": "DejaVuSans.ttf",
    "bold": "DejaVuSans-Bold.ttf", "fett": "DejaVuSans-Bold.ttf",
}


def _font(size: int, font: str | None):
    """Mitgelieferte DejaVu-Schrift (mit Umlauten), 'bold' oder ein eigener TTF-Pfad."""
    path = os.path.join(FONT_DIR, FONTS[font]) if font in FONTS else font
    return ImageFont.truetype(path, size)


def _wrap(draw: ImageDraw.ImageDraw, text: str, font, max_width: int | None) -> str:
    if not max_width:
        return text
    lines = []
    for para in text.split("\n"):
        line = ""
        for word in para.split(" "):
            test = f"{line} {word}".strip()
            if line and draw.textlength(test, font=font) > max_width:
                lines.append(line)
                line = word
            else:
                line = test
        lines.append(line)
    return "\n".join(lines)


def quantize(img: Image.Image, dither: bool) -> Image.Image:
    """Auf die drei Displayfarben abbilden, Ergebnis als RGB."""
    q = img.convert("RGB").quantize(
        palette=_PALETTE,
        dither=Image.Dither.FLOYDSTEINBERG if dither else Image.Dither.NONE,
    )
    return q.convert("RGB")


def _load_image(el: dict, loader) -> Image.Image:
    data = loader(el)
    img = Image.open(io.BytesIO(data)) if isinstance(data, (bytes, bytearray)) else data
    img = img.convert("RGB")
    w, h = el.get("width"), el.get("height")
    if w and h:
        if el.get("fit", "contain") == "stretch":
            img = img.resize((int(w), int(h)))
        else:
            img.thumbnail((int(w), int(h)))
    return quantize(img, el.get("dither", True))


def render(payload: list[dict], background="white", rotate: int = 0, image_loader=None) -> Image.Image:
    """Zeichnet die Elemente und liefert ein RGB-Bild in Leinwandgroesse."""
    size = canvas_size(rotate)
    img = Image.new("RGB", size, color(background, WHITE) or WHITE)
    draw = ImageDraw.Draw(img)
    draw.fontmode = "1"   # ohne Kantenglaettung: klare Pixel auf dem E-Paper
    for el in payload:
        if "y" not in el:
            # YAML 1.1 liest ein unquotiertes "y:" als true
            for key in (True, "true", "True"):
                if key in el:
                    el = {**el, "y": el[key]}
                    break
        kind = el.get("type")
        if el.get("visible", True) in (False, "false", "off", 0):
            continue
        if kind == "text":
            font = _font(int(el.get("size", 20)), el.get("font"))
            text = _wrap(draw, str(el.get("value", "")), font, el.get("max_width"))
            draw.multiline_text(
                (el.get("x", 0), el.get("y", 0)), text, fill=color(el.get("color")), font=font,
                anchor=el.get("anchor", "la"), align=el.get("align", "left"),
                spacing=el.get("spacing", 4),
            )
        elif kind == "rectangle":
            draw.rectangle(
                [el["x_start"], el["y_start"], el["x_end"], el["y_end"]],
                fill=color(el.get("fill"), None), outline=color(el.get("outline"), BLACK),
                width=el.get("width", 1),
            )
        elif kind == "line":
            draw.line(
                [el["x_start"], el["y_start"], el["x_end"], el["y_end"]],
                fill=color(el.get("color", el.get("fill"))), width=el.get("width", 1),
            )
        elif kind == "circle":
            r = el["radius"]
            draw.ellipse(
                [el["x"] - r, el["y"] - r, el["x"] + r, el["y"] + r],
                fill=color(el.get("fill"), None), outline=color(el.get("outline"), BLACK),
                width=el.get("width", 1),
            )
        elif kind == "progress_bar":
            x0, y0, x1, y1 = el["x_start"], el["y_start"], el["x_end"], el["y_end"]
            p = max(0.0, min(100.0, float(el.get("progress", 0)))) / 100
            draw.rectangle([x0, y0, x1, y1], outline=color(el.get("outline"), BLACK),
                           width=el.get("width", 1))
            if p > 0:
                draw.rectangle([x0, y0, x0 + (x1 - x0) * p, y1], fill=color(el.get("fill"), RED))
        elif kind == "image":
            if image_loader is None:
                raise ValueError("Bilder werden hier nicht unterstuetzt")
            img.paste(_load_image(el, image_loader), (int(el.get("x", 0)), int(el.get("y", 0))))
        else:
            raise ValueError(f"unbekannter Elementtyp: {kind}")
    return img


def to_planes(img: Image.Image, rotate: int = 0, dither: bool = False) -> bytes:
    """Leinwand -> Rohformat 0 (S/W-Ebene, dann Rot-Ebene) fuer das Display."""
    if rotate:
        img = img.rotate(-rotate, expand=True)   # im Uhrzeigersinn
    if img.size != (WIDTH, HEIGHT):
        raise ValueError(f"Bildgroesse {img.size} passt nicht zu {WIDTH}x{HEIGHT}")
    q = img.convert("RGB").quantize(
        palette=_PALETTE,
        dither=Image.Dither.FLOYDSTEINBERG if dither else Image.Dither.NONE,
    )
    px = q.load()
    bw = bytearray(b"\xff" * PLANE)
    red = bytearray(PLANE)
    for x in range(WIDTH):
        base = x * COL_BYTES
        for y in range(HEIGHT):
            c = px[x, y]
            if c:
                idx = base + (y >> 3)
                bit = 0x80 >> (y & 7)
                if c == 1:
                    bw[idx] &= ~bit
                else:
                    red[idx] |= bit
    return bytes(bw) + bytes(red)


def planes_to_image(data: bytes) -> Image.Image:
    """Rohformat zurueck in ein RGB-Bild (Vorschau)."""
    img = Image.new("RGB", (WIDTH, HEIGHT), WHITE)
    px = img.load()
    for x in range(WIDTH):
        for y in range(HEIGHT):
            idx = x * COL_BYTES + (y >> 3)
            bit = 0x80 >> (y & 7)
            if data[PLANE + idx] & bit:
                px[x, y] = RED
            elif not data[idx] & bit:
                px[x, y] = BLACK
    return img
