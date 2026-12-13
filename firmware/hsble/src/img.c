/*
 * Bildspeicher im Flash und Upload-Protokoll (Steuer-Merkmal).
 * Beschreibung fuer die Gegenseite: firmware/hsble/PROTOCOL.md
 */
#include "tl_common.h"
#include "drivers.h"
#include "stack/ble/ble.h"
#include "app_config.h"
#include "img.h"

#define IMG_MAGIC 0x4d495348   /* "HSIM" */

RAM img_header_t img_hdr;
RAM u8 img_refresh_pending;
RAM u8 img_reboot_pending;
RAM u32 img_last_rx_tick;

/* laufender Upload */
RAM static u8 up_active;
RAM static u32 up_id;
RAM static u32 up_len;
RAM static u32 up_pos;
RAM static u8 up_format;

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

static void reply(u8 cmd, u8 status, const u8 *extra, int n)
{
    u8 buf[8];
    buf[0] = cmd;
    buf[1] = status;
    for (int i = 0; i < n && i < 6; ++i) {
        buf[2 + i] = extra[i];
    }
    bls_att_pushNotifyData(IMG_CTRL_DP_H, buf, 2 + n);
}

/* Schreibt Daten seitenweise (Flash-Seiten sind 256 Byte, ein Schreibbefehl
 * darf keine Seitengrenze ueberschreiten). Sektoren werden beim ersten
 * Betreten geloescht, damit nie viele Loeschungen am Stueck die Verbindung
 * blockieren. */
static void store(u32 pos, u8 *data, int n)
{
    while (n > 0) {
        u32 addr = IMG_DATA_ADDR + pos;
        if ((addr & 0xfff) == 0) {
            flash_erase_sector(addr);
        }
        int chunk = 256 - (addr & 0xff);
        if (chunk > n) {
            chunk = n;
        }
        flash_write_page(addr, chunk, data);
        pos += chunk;
        data += chunk;
        n -= chunk;
    }
}

static u32 stored_crc(u32 len)
{
    u8 buf[256];
    u32 crc = 0;
    for (u32 off = 0; off < len; off += sizeof(buf)) {
        int n = len - off < sizeof(buf) ? len - off : sizeof(buf);
        flash_read_page(IMG_DATA_ADDR + off, n, buf);
        crc = img_crc32(crc, buf, n);
    }
    return crc;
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
        /* altes Bild ungueltig machen, bevor neue Daten kommen */
        flash_erase_sector(IMG_HDR_ADDR);
        img_hdr.magic = 0;
        img_hdr.id = 0;
        up_active = 1;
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
        if (!up_active || len < 5) {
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
        store(off, pl + 5, n);
        up_pos += n;
        break;
    }
    case IMG_CMD_END: {
        if (!up_active || len < 5 || up_pos != up_len) {
            wr32(extra, up_pos);
            reply(IMG_CMD_END, IMG_ERR_STATE, extra, 4);
            break;
        }
        u32 crc = stored_crc(up_len);
        if (crc != rd32(pl + 1)) {
            wr32(extra, crc);
            reply(IMG_CMD_END, IMG_ERR_CRC, extra, 4);
            up_active = 0;
            break;
        }
        img_header_t h;
        h.magic = IMG_MAGIC;
        h.id = up_id;
        h.length = up_len;
        h.crc = crc;
        h.format = up_format;
        flash_write_page(IMG_HDR_ADDR, sizeof(h), (u8 *)&h);
        img_init();
        up_active = 0;
        reply(IMG_CMD_END, img_valid() ? IMG_OK : IMG_ERR_CRC, 0, 0);
        if (img_valid()) {
            img_refresh_pending = 1;
        }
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
