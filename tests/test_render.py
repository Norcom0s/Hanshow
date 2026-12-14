from custom_components.hanshow_ble.const import PLANE
from custom_components.hanshow_ble.render import planes_to_image, render, to_planes


def test_roundtrip_colors():
    payload = [
        {"type": "rectangle", "x_start": 0, "y_start": 0, "x_end": 99, "y_end": 49, "fill": "red", "outline": "red"},
        {"type": "rectangle", "x_start": 100, "y_start": 0, "x_end": 199, "y_end": 49, "fill": "black"},
        {"type": "text", "value": "Grüße 23,5 °C", "x": 10, "y": 60, "size": 30},
        {"type": "progress_bar", "x_start": 10, "y_start": 120, "x_end": 370, "y_end": 140, "progress": 40},
        {"type": "line", "x_start": 0, "y_start": 183, "x_end": 383, "y_end": 183, "width": 1},
        {"type": "circle", "x": 330, "y": 40, "radius": 20, "fill": "red"},
    ]
    img = render(payload)
    data = to_planes(img)
    assert len(data) == 2 * PLANE
    back = planes_to_image(data)
    assert back.getpixel((50, 25)) == (255, 0, 0)
    assert back.getpixel((150, 25)) == (0, 0, 0)
    assert back.getpixel((250, 25)) == (255, 255, 255)
    assert back.getpixel((200, 183)) == (0, 0, 0)
    # Pixel (0,0) rot -> Byte 0 Bit 0x80 in der Rot-Ebene
    assert data[PLANE] & 0x80


def test_rotation_portrait():
    img = render([{"type": "rectangle", "x_start": 0, "y_start": 0, "x_end": 9, "y_end": 9, "fill": "red", "outline": "red"}], rotate=90)
    assert img.size == (184, 384)
    back = planes_to_image(to_planes(img, rotate=90))
    # Ecke oben links im Hochformat liegt nach Drehung im Uhrzeigersinn oben rechts
    assert back.getpixel((380, 3)) == (255, 0, 0)
