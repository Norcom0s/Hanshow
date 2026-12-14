/*
 * Bildspeicher im Flash und Upload-Protokoll (Steuer-Merkmal).
 * Beschreibung fuer die Gegenseite: firmware/hsble/PROTOCOL.md
 */
#include "tl_common.h"
#include "drivers.h"
#include "stack/ble/ble.h"
#include "app_config.h"
#include "img.h"
#include "fb.h"

#define IMG_MAGIC 0x4d495348   /* "HSIM" */

RAM img_header_t img_hdr;
RAM u8 img_refresh_pending;
RAM u8 img_reboot_pending;
RAM u8 img_save_pending;
RAM u32 img_last_rx_tick;

/* laufender Upload */
RAM u8 img_upload_active;
RAM static u32 up_id;
RAM static u32 up_len;
RAM static u32 up_pos;
RAM static u8 up_format;
RAM static u32 up_crc;

static inline u32 rd32(const u8 *p)
{
    return p[0] | (p[1] << 8) | (p[2] << 16) | ((u32)p[3] << 24);
}

static inline void wr32(u8 *p, u32 v)
{
    p[0] = v;
    p[1] = v >> 8;
    p[2] = v >> 16;
    p[3] = v >> 24;
}

u32 img_crc32(u32 crc, const u8 *p, int n)
{
    crc = ~crc;
    while (n--) {
        crc ^= *p++;
        for (int k = 0; k < 8; ++k) {
            crc = (crc >> 1) ^ (0xedb88320 & -(crc & 1));
        }
    }
    return ~crc;
}

void img_init(void)
{
    flash_read_page(IMG_HDR_ADDR, sizeof(img_hdr), (u8 *)&img_hdr);
    if (img_hdr.magic != IMG_MAGIC || img_hdr.format != IMG_FORMAT_RAW ||
        img_hdr.length != IMG_RAW_SIZE) {
        img_hdr.magic = 0;
        img_hdr.id = 0;
    }
}

int img_valid(void)
{
    return img_hdr.magic == IMG_MAGIC;
}

/* Antworten werden nicht im Schreib-Callback verschickt (der Stack lehnt
 * Notifys dort bzw. waehrend der Dienstsuche ab), sondern gepuffert und aus
 * der Hauptschleife gesendet, bis der Stack sie annimmt. */
RAM static u8 rep_buf[2][8];
RAM static u8 rep_len[2];
RAM u8 img_reply_pending;

static void reply(u8 cmd, u8 status, const u8 *extra, int n)
{
    int slot = rep_len[0] ? 1 : 0;   /* hoechstens zwei offen, sonst letzte ueberschreiben */
    u8 *buf = rep_buf[slot];
    buf[0] = cmd;
    buf[1] = status;
    for (int i = 0; i < n && i < 6; ++i) {
        buf[2 + i] = extra[i];
    }
    rep_len[slot] = 2 + (n < 6 ? n : 6);
    img_reply_pending = 1;
}

void img_flush_reply(void)
{
    while (rep_len[0]) {
        if (bls_att_pushNotifyData(IMG_CTRL_DP_H, rep_buf[0], rep_len[0]) != BLE_SUCCESS) {
            return;                      /* spaeter nochmal */
        }
        memcpy(rep_buf[0], rep_buf[1], sizeof(rep_buf[0]));
        rep_len[0] = rep_len[1];
        rep_len[1] = 0;
    }
    img_reply_pending = 0;
}

void img_drop_replies(void)
{
    rep_len[0] = rep_len[1] = 0;
    img_reply_pending = 0;
}

/* Speichert das empfangene Bild (fb_buf) im Flash. Wird erst nach dem
 * Trennen aus der Hauptschleife aufgerufen: Flash-Loeschen blockiert die CPU
 * bis zu 300 ms und darf nicht in eine laufende Verbindung fallen. */
void img_save_to_flash(void)
{
    flash_erase_sector(IMG_HDR_ADDR);
    img_hdr.magic = 0;
    for (int s = 0; s < IMG_DATA_SECTORS; ++s) {
        flash_erase_sector(IMG_DATA_ADDR + s * 0x1000);
    }
    for (u32 off = 0; off < up_len; off += 256) {
        u32 n = up_len - off < 256 ? up_len - off : 256;
        flash_write_page(IMG_DATA_ADDR + off, n, fb_buf + off);
    }
    /* zuruecklesen und pruefen */
    u8 buf[256];
    u32 crc = 0;
    for (u32 off = 0; off < up_len; off += sizeof(buf)) {
        u32 n = up_len - off < sizeof(buf) ? up_len - off : sizeof(buf);
        flash_read_page(IMG_DATA_ADDR + off, n, buf);
        crc = img_crc32(crc, buf, n);
    }
    if (crc == up_crc) {
        img_header_t h;
        h.magic = IMG_MAGIC;
        h.id = up_id;
        h.length = up_len;
        h.crc = crc;
        h.format = up_format;
        flash_write_page(IMG_HDR_ADDR, sizeof(h), (u8 *)&h);
    }
    img_init();
    img_save_pending = 0;
}

extern u8 app_busy(void);
extern u16 app_vbat_mv(void);

int img_ctrl_write(void *p)
{
    rf_packet_att_write_t *req = (rf_packet_att_write_t *)p;
    u8 *pl = &req->value;
    int len = req->l2capLen - 3;
    img_last_rx_tick = clock_time();
    if (len < 1) {
        return 0;
    }
    u8 extra[4];

    switch (pl[0]) {
    case IMG_CMD_BEGIN: {
        if (len < 10) {
            reply(IMG_CMD_BEGIN, IMG_ERR_PARAM, 0, 0);
            break;
        }
        u32 id = rd32(pl + 1);
        u32 n = rd32(pl + 5);
        u8 fmt = pl[9];
        if (fmt != IMG_FORMAT_RAW || n != IMG_RAW_SIZE) {
            reply(IMG_CMD_BEGIN, IMG_ERR_PARAM, 0, 0);
            break;
        }
        if (app_busy()) {
            reply(IMG_CMD_BEGIN, IMG_ERR_BUSY, 0, 0);
            break;
        }
        u16 mv = app_vbat_mv();
        if (mv && mv < VBAT_MIN_MV) {
            reply(IMG_CMD_BEGIN, IMG_ERR_BATTERY, 0, 0);
            break;
        }
        /* Daten landen im RAM (fb_buf), der Flash wird erst nach dem Trennen
         * beschrieben. Bis dahin kein Deep Sleep, sonst geht der Puffer verloren. */
        bls_pm_setSuspendMask(SUSPEND_ADV | SUSPEND_CONN);
        img_upload_active = 1;
        up_id = id;
        up_len = n;
        up_pos = 0;
        up_format = fmt;
        u16 mtu = blc_att_getEffectiveMtuSize(0);
        extra[0] = mtu;
        extra[1] = mtu >> 8;
        reply(IMG_CMD_BEGIN, IMG_OK, extra, 2);
        break;
    }
    case IMG_CMD_DATA: {
        if (!img_upload_active || len < 5) {
            reply(IMG_CMD_DATA, IMG_ERR_STATE, 0, 0);
            break;
        }
        u32 off = rd32(pl + 1);
        int n = len - 5;
        if (off != up_pos || off + n > up_len) {
            /* Gegenseite soll ab up_pos weitersenden */
            wr32(extra, up_pos);
            reply(IMG_CMD_DATA, IMG_ERR_OFFSET, extra, 4);
            break;
        }
        memcpy(fb_buf + off, pl + 5, n);
        up_pos += n;
        break;
    }
    case IMG_CMD_END: {
        if (!img_upload_active || len < 5 || up_pos != up_len) {
            wr32(extra, up_pos);
            reply(IMG_CMD_END, IMG_ERR_STATE, extra, 4);
            break;
        }
        u32 crc = img_crc32(0, fb_buf, up_len);
        img_upload_active = 0;
        if (crc != rd32(pl + 1)) {
            wr32(extra, crc);
            reply(IMG_CMD_END, IMG_ERR_CRC, extra, 4);
            break;
        }
        up_crc = crc;
        img_save_pending = 1;
        img_refresh_pending = 1;
        reply(IMG_CMD_END, IMG_OK, 0, 0);
        break;
    }
    case IMG_CMD_REDRAW:
        if (!img_valid()) {
            reply(IMG_CMD_REDRAW, IMG_ERR_NO_IMAGE, 0, 0);
        } else if (app_busy()) {
            reply(IMG_CMD_REDRAW, IMG_ERR_BUSY, 0, 0);
        } else {
            reply(IMG_CMD_REDRAW, IMG_OK, 0, 0);
            img_refresh_pending = 1;
        }
        break;
    case IMG_CMD_REBOOT:
        reply(IMG_CMD_REBOOT, IMG_OK, 0, 0);
        img_reboot_pending = 1;
        break;
    default:
        reply(pl[0], IMG_ERR_PARAM, 0, 0);
        break;
    }
    return 0;
}

static void flash_src(int plane, u32 off, u8 *buf, int n)
{
    flash_read_page(IMG_DATA_ADDR + plane * EPD_PLANE_SIZE + off, n, buf);
}

void img_draw_from_flash(epd_result_t *res)
{
    epd_show_src(flash_src, res);
}
