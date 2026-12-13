#pragma once
#include "tl_common.h"

/* UC81xx-artiger Controller, 184 x 384, Schwarz/Weiss/Rot.
 * Ablauf (am 13.12.2026 auf Max' Schild gemessen): Reset, 0x04 PON (~150 ms),
 * 0x10 S/W-Ebene (1 = weiss), 0x13 Rot-Ebene (1 = rot), 0x12 Refresh (~19 s),
 * 0x02 POF, 0x07 0xA5 Deep Sleep. */
enum {
    EPD_COL_BYTES = 23,
    EPD_ROWS = 384,
    EPD_PLANE_SIZE = EPD_COL_BYTES * EPD_ROWS
};

typedef struct {
    u16 pon_ms;
    u16 drf_ms;
    u8 ok;
} epd_result_t;

/* Schaltet das Display ein, uebertraegt beide Ebenen, refresht, und schaltet
 * Display und Versorgung wieder ab. */
void epd_show(const u8 *bw_plane, const u8 *red_plane, epd_result_t *res);

/* Wie epd_show, die Ebenen kommen aber stueckweise aus einer Quelle (z. B. Flash).
 * plane 0 = Schwarz/Weiss, 1 = Rot; off/n in Bytes innerhalb der Ebene. */
typedef void (*epd_src_t)(int plane, u32 off, u8 *buf, int n);
void epd_show_src(epd_src_t src, epd_result_t *res);
