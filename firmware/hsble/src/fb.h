#pragma once
#include "tl_common.h"
#include "epd.h"

/* Framebuffer im Querformat: x 0..383 (links nach rechts), y 0..183 (oben nach unten). */
enum {
    FB_W = 384,
    FB_H = 184
};

typedef enum {
    WHITE = 0,
    BLACK = 1,
    RED = 2
} color_t;

extern u8 fb_buf[2 * EPD_PLANE_SIZE];
#define fb_bw fb_buf
#define fb_red (fb_buf + EPD_PLANE_SIZE)

void fb_clear(color_t c);
void fb_pixel(int x, int y, color_t c);
void fb_rect(int x, int y, int w, int h, color_t c);
void fb_frame(int x, int y, int w, int h, int t, color_t c);
/* Text in UTF-8 (ASCII plus Ae Oe Ue ae oe ue ss Grad). Liefert die x-Position nach dem Text. */
int fb_text(int x, int y, const char *s, color_t c, int scale);
int fb_text_width(const char *s, int scale);
