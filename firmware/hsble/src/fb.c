#include "fb.h"
#include "font.h"
#include "app_config.h"

/* beide Ebenen am Stueck: dient auch als Empfangspuffer fuer Bilder per Bluetooth */
u8 fb_buf[2 * EPD_PLANE_SIZE] __attribute__((section(".noinit")));

void fb_clear(color_t c)
{
    u8 bw = c == BLACK ? 0x00 : 0xff;
    u8 red = c == RED ? 0xff : 0x00;
    for (int i = 0; i < EPD_PLANE_SIZE; ++i) {
        fb_bw[i] = bw;
        fb_red[i] = red;
    }
}

void fb_pixel(int x, int y, color_t c)
{
    if ((unsigned)x >= FB_W || (unsigned)y >= FB_H) {
        return;
    }
#if FB_FLIP_X
    x = FB_W - 1 - x;
#endif
#if FB_FLIP_Y
    y = FB_H - 1 - y;
#endif
    /* Controller: 384 Zeilen zu je 23 Bytes (184 Pixel), MSB zuerst */
    int idx = x * EPD_COL_BYTES + (y >> 3);
    u8 bit = 0x80 >> (y & 7);
    switch (c) {
    case WHITE:
        fb_bw[idx] |= bit;
        fb_red[idx] &= ~bit;
        break;
    case BLACK:
        fb_bw[idx] &= ~bit;
        fb_red[idx] &= ~bit;
        break;
    case RED:
        fb_bw[idx] |= bit;
        fb_red[idx] |= bit;
        break;
    }
}

void fb_rect(int x, int y, int w, int h, color_t c)
{
    for (int yy = y; yy < y + h; ++yy) {
        for (int xx = x; xx < x + w; ++xx) {
            fb_pixel(xx, yy, c);
        }
    }
}

void fb_frame(int x, int y, int w, int h, int t, color_t c)
{
    fb_rect(x, y, w, t, c);
    fb_rect(x, y + h - t, w, t, c);
    fb_rect(x, y, t, h, c);
    fb_rect(x + w - t, y, t, h, c);
}

/* UTF-8 -> Glyph-Index im Font, -1 fuer unbekannt */
static int next_glyph(const char **ps)
{
    const u8 *s = (const u8 *)*ps;
    u32 cp = *s++;
    if (cp >= 0xc0 && (*s & 0xc0) == 0x80) {
        cp = ((cp & 0x1f) << 6) | (*s++ & 0x3f);
    }
    *ps = (const char *)s;
    if (cp >= 0x20 && cp < 0x7f) {
        return cp - 0x20;
    }
    switch (cp) {
    case 0xc4: return 95;   /* Ae */
    case 0xd6: return 96;   /* Oe */
    case 0xdc: return 97;   /* Ue */
    case 0xe4: return 98;   /* ae */
    case 0xf6: return 99;   /* oe */
    case 0xfc: return 100;  /* ue */
    case 0xdf: return 101;  /* ss */
    case 0xb0: return 102;  /* Grad */
    default: return '?' - 0x20;
    }
}

int fb_text_width(const char *s, int scale)
{
    int n = 0;
    while (*s) {
        next_glyph(&s);
        ++n;
    }
    return n * FONT_W * scale;
}

int fb_text(int x, int y, const char *s, color_t c, int scale)
{
    while (*s) {
        const u16 *g = font_bits[next_glyph(&s)];
        for (int row = 0; row < FONT_H; ++row) {
            u16 bits = g[row];
            for (int col = 0; col < FONT_W; ++col) {
                if (bits & (0x8000 >> col)) {
                    if (scale == 1) {
                        fb_pixel(x + col, y + row, c);
                    } else {
                        fb_rect(x + col * scale, y + row * scale, scale, scale, c);
                    }
                }
            }
        }
        x += FONT_W * scale;
    }
    return x;
}
