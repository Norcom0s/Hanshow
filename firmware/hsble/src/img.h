#pragma once
#include "tl_common.h"
#include "epd.h"

/* Bildformat 0: beide Ebenen roh, wie der Controller sie erwartet
 * (erst Schwarz/Weiss mit 1 = weiss, dann Rot mit 1 = rot), je 23 x 384 Bytes. */
#define IMG_FORMAT_RAW   0
#define IMG_RAW_SIZE     (2 * EPD_PLANE_SIZE)

/* Befehle auf dem Steuer-Merkmal (erstes Byte) */
enum {
    IMG_CMD_BEGIN  = 0x01,   /* u32 bild_id, u32 laenge, u8 format */
    IMG_CMD_DATA   = 0x02,   /* u32 offset, daten... */
    IMG_CMD_END    = 0x03,   /* u32 crc32 ueber alle Daten */
    IMG_CMD_REDRAW = 0x04,   /* gespeichertes Bild neu zeichnen */
    IMG_CMD_REBOOT = 0x05,
};

/* Statuscodes in den Antworten */
enum {
    IMG_OK = 0,
    IMG_ERR_PARAM = 1,
    IMG_ERR_OFFSET = 2,
    IMG_ERR_CRC = 3,
    IMG_ERR_STATE = 4,
    IMG_ERR_BATTERY = 5,
    IMG_ERR_BUSY = 6,
    IMG_ERR_NO_IMAGE = 7,
};

/* Statusbits (Werbung und Info-Merkmal) */
#define IMG_FLAG_VALID        0x01   /* ein Bild liegt im Flash */
#define IMG_FLAG_BUSY         0x02   /* Display wird gerade aktualisiert */
#define IMG_FLAG_LOW_BATTERY  0x04
#define IMG_FLAG_REFRESH_FAIL 0x08   /* letzter Refresh lief in einen Timeout */

typedef struct {
    u32 magic;
    u32 id;
    u32 length;
    u32 crc;
    u8 format;
} img_header_t;

extern img_header_t img_hdr;      /* gueltiges Bild im Flash, magic != 0 wenn vorhanden */
extern u8 img_refresh_pending;    /* Hauptschleife soll das Bild aus dem Flash zeichnen */
extern u8 img_reboot_pending;
extern u8 img_save_pending;      /* empfangenes Bild liegt in fb_buf und muss in den Flash */
extern u8 img_upload_active;     /* Upload laeuft, Daten in fb_buf */
extern u32 img_last_rx_tick;    /* letzter Schreibzugriff auf das Steuer-Merkmal */

void img_init(void);
extern u8 img_reply_pending;
/* gepufferte Antworten per Notify senden (Hauptschleife) */
void img_flush_reply(void);
void img_drop_replies(void);
int img_valid(void);
/* ATT-Schreib-Handler fuer das Steuer-Merkmal */
int img_ctrl_write(void *p);
/* Schreibt fb_buf in den Flash (nur ohne Verbindung aufrufen) */
void img_save_to_flash(void);
/* Zeichnet das Bild aus dem Flash (blockiert waehrend des Refreshs) */
void img_draw_from_flash(epd_result_t *res);
u32 img_crc32(u32 crc, const u8 *p, int n);
