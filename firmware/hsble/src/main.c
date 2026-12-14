/*
 * Hanshow Nebular 350R-N - eigene Firmware, Stufe 2: Bluetooth LE.
 *
 * Ablauf:
 *   Einschalten -> gespeichertes Bild zeichnen (oder Statusbild mit Name/MAC)
 *   -> verbindbare BLE-Werbung alle ADV_INTERVAL_MS, dazwischen Deep Sleep
 *      mit 32-KB-RAM-Retention (wenige uA)
 *   -> Home Assistant verbindet sich, schickt ein Bild (Bilddienst, PROTOCOL.md)
 *   -> Verbindung wird getrennt, Bild wird gezeichnet, weiter werben.
 *
 * Die Werbung enthaelt Batteriespannung und die ID des angezeigten Bildes,
 * Home Assistant muss sich also nur verbinden, wenn sich das Bild aendert.
 * Firmware-Updates gehen ueber den Telink-OTA-Dienst (kein SWS mehr noetig).
 */
#include "tl_common.h"
#include "drivers.h"
#include "stack/ble/ble.h"
#include "vendor/common/blt_common.h"
#include "app_config.h"
#include "board.h"
#include "epd.h"
#include "fb.h"
#include "img.h"

#define CONN_IDLE_TIMEOUT_S 30   /* Verbindung ohne Befehle wird danach getrennt */

extern u8 att_dev_name[12];
extern u8 img_info[16];
extern void my_att_init(void);

RAM u8 blt_rxfifo_b[64 * 16];
RAM my_fifo_t blt_rxfifo = {64, 16, 0, 0, blt_rxfifo_b};
RAM u8 blt_txfifo_b[40 * 16];
RAM my_fifo_t blt_txfifo = {40, 16, 0, 0, blt_txfifo_b};

RAM static u8 mac_public[6];
RAM static u8 connected;
RAM static u8 busy;              /* Display-Refresh laeuft */
RAM static u8 refresh_failed;
RAM static u16 vbat_mv;
RAM static u32 minute_tick;      /* Systemtakt laeuft nach 268 s ueber, daher Minutenzaehler */
RAM static u16 minutes;
RAM static u16 vbat_minute;
RAM static u32 conn_tick;
RAM static u32 pending_tick;
RAM static u8 ota_running;

/* Werbung: Flags, Name, Herstellerdaten (0xFFFF = keine registrierte Firma) */
RAM static u8 adv_data[] = {
    2, 0x01, 0x06,
    13, 0x09, 'H', 'S', '3', '5', '0', '-', '0', '0', '0', '0', '0', '0',
    11, 0xff, 0xff, 0xff,
    /* [21] Protokoll */ 0x01,
    /* [22] VBAT mV   */ 0x00, 0x00,
    /* [24] Bild-ID   */ 0x00, 0x00, 0x00, 0x00,
    /* [28] Flags     */ 0x00,
};
#define ADV_PROTO 21

_attribute_ram_code_ void irq_handler(void)
{
    irq_blt_sdk_handler();
}

u8 app_busy(void)
{
    return busy || img_refresh_pending;
}

u16 app_vbat_mv(void)
{
    return vbat_mv;
}

static u16 battery_mv(void)
{
    adc_init();
    adc_vbat_init(PIN_VBAT_ADC);
    adc_power_on_sar_adc(1);
    u16 mv = adc_sample_and_get_result();
    adc_power_on_sar_adc(0);
    return mv;
}

static u8 status_flags(void)
{
    u8 f = 0;
    if (img_valid()) {
        f |= IMG_FLAG_VALID;
    }
    if (app_busy()) {
        f |= IMG_FLAG_BUSY;
    }
    if (vbat_mv && vbat_mv < 2400) {
        f |= IMG_FLAG_LOW_BATTERY;
    }
    if (refresh_failed) {
        f |= IMG_FLAG_REFRESH_FAIL;
    }
    return f;
}

static void update_status(void)
{
    u8 *p = adv_data + ADV_PROTO;
    u32 id = img_valid() ? img_hdr.id : 0;
    p[1] = vbat_mv;
    p[2] = vbat_mv >> 8;
    p[3] = id;
    p[4] = id >> 8;
    p[5] = id >> 16;
    p[6] = id >> 24;
    p[7] = status_flags();
    bls_ll_setAdvData(adv_data, sizeof(adv_data));

    img_info[0] = 1;                      /* Protokollversion */
    img_info[1] = FW_VERSION_NUM;
    img_info[2] = FW_VERSION_NUM >> 8;
    img_info[3] = FB_W & 0xff;
    img_info[4] = FB_W >> 8;
    img_info[5] = FB_H & 0xff;
    img_info[6] = FB_H >> 8;
    img_info[7] = 3;                      /* Farben: weiss, schwarz, rot */
    img_info[8] = 1 << IMG_FORMAT_RAW;    /* unterstuetzte Formate */
    img_info[9] = vbat_mv;
    img_info[10] = vbat_mv >> 8;
    img_info[11] = p[3];
    img_info[12] = p[4];
    img_info[13] = p[5];
    img_info[14] = p[6];
    img_info[15] = p[7];
}

/* ---- Statusbild beim ersten Start ohne gespeichertes Bild ---- */

static char *put_str(char *p, const char *s)
{
    while (*s) {
        *p++ = *s++;
    }
    *p = 0;
    return p;
}

static char *put_hex(char *p, u8 v)
{
    static const char hex[] = "0123456789ABCDEF";
    *p++ = hex[v >> 4];
    *p++ = hex[v & 15];
    *p = 0;
    return p;
}

static char *put_uint(char *p, u32 v)
{
    char tmp[10];
    int n = 0;
    do {
        tmp[n++] = '0' + v % 10;
        v /= 10;
    } while (v);
    while (n) {
        *p++ = tmp[--n];
    }
    *p = 0;
    return p;
}

static void draw_status_screen(void)
{
    char line[48];
    char *p;

    fb_clear(WHITE);
    fb_rect(0, 0, FB_W, 50, RED);
    const char *title = "HANSHOW 350R-N";
    fb_text((FB_W - fb_text_width(title, 2)) / 2, 3, title, WHITE, 2);

    fb_text(8, 58, "Bluetooth bereit, warte auf", BLACK, 1);
    fb_text(8, 80, "Home Assistant.", BLACK, 1);

    p = put_str(line, "Name: ");
    memcpy(p, att_dev_name, sizeof(att_dev_name));
    p[sizeof(att_dev_name)] = 0;
    fb_text(8, 108, line, BLACK, 1);

    p = put_str(line, "MAC: ");
    for (int i = 5; i >= 0; --i) {
        p = put_hex(p, mac_public[i]);
        if (i) {
            *p++ = ':';
        }
    }
    *p = 0;
    fb_text(8, 130, line, BLACK, 1);

    p = put_str(line, "FW ");
    p = put_str(p, FW_VERSION);
    p = put_str(p, "  Batt. ");
    p = put_uint(p, vbat_mv);
    put_str(p, " mV");
    fb_text(8, 154, line, BLACK, 1);

    fb_frame(0, 0, FB_W, FB_H, 1, BLACK);
}

/* ---- Display aktualisieren (blockiert ~20 s, BLE ist dabei aus) ---- */

static void redraw(int from_flash)
{
    if (vbat_mv && vbat_mv < VBAT_MIN_MV) {
        return;
    }
    busy = 1;
    epd_result_t res;
    if (from_flash) {
        img_draw_from_flash(&res);
    } else {
        draw_status_screen();
        epd_show(fb_bw, fb_red, &res);
    }
    refresh_failed = !res.ok;
    busy = 0;
}

/* ---- BLE-Ereignisse ---- */

_attribute_ram_code_ static void set_rf_power(u8 e, u8 *p, int n)
{
    rf_set_power_level_index(RF_POWER_P3p01dBm);
}

static void on_connect(u8 e, u8 *p, int n)
{
    connected = 1;
    conn_tick = clock_time();
    img_last_rx_tick = conn_tick;
    /* schnelles Intervall (10-20 ms) fuer den Bildupload, 4 s Timeout */
    bls_l2cap_requestConnParamUpdate(8, 16, 0, 400);
}

static void on_disconnect(u8 e, u8 *p, int n)
{
    connected = 0;
    ota_running = 0;
    img_upload_active = 0;          /* abgebrochener Upload: Puffer verwerfen */
}

static void on_ota_start(void)
{
    ota_running = 1;
    bls_l2cap_requestConnParamUpdate(8, 16, 0, 400);
}

static void ble_init(void)
{
    u8 mac_random_static[6];
    blc_initMacAddress(CFG_ADR_MAC, mac_public, mac_random_static);

    /* Name aus den unteren 3 MAC-Bytes */
    u8 *nm = att_dev_name + 6;
    for (int i = 2; i >= 0; --i) {
        put_hex((char *)nm, mac_public[i]);
        nm += 2;
    }
    memcpy(adv_data + 5, att_dev_name, sizeof(att_dev_name));

    blc_ll_initBasicMCU();
    blc_ll_initStandby_module(mac_public);
    blc_ll_initAdvertising_module(mac_public);
    blc_ll_initConnection_module();
    blc_ll_initSlaveRole_module();
    blc_ll_initPowerManagement_module();

    blc_gap_peripheral_init();
    my_att_init();
    blc_l2cap_register_handler(blc_l2cap_packet_receive);
    blc_smp_setSecurityLevel(No_Security);
    blc_att_setRxMtuSize(247);

    u16 itv = ADV_INTERVAL_MS * 16 / 10;   /* Einheit 0,625 ms */
    bls_ll_setAdvParam(itv, itv + 50, ADV_TYPE_CONNECTABLE_UNDIRECTED, OWN_ADDRESS_PUBLIC,
                       0, NULL, BLT_ENABLE_ADV_ALL, ADV_FP_NONE);
    update_status();
    bls_ll_setScanRspData(adv_data + 3, 14);   /* Name auch in der Scan-Antwort */
    bls_ll_setAdvEnable(1);
    set_rf_power(0, 0, 0);

    bls_app_registerEventCallback(BLT_EV_FLAG_SUSPEND_EXIT, &set_rf_power);
    bls_app_registerEventCallback(BLT_EV_FLAG_CONNECT, &on_connect);
    bls_app_registerEventCallback(BLT_EV_FLAG_TERMINATE, &on_disconnect);

    /* Firmware-Update ueber Bluetooth: neuer Code nach 0x20000 bzw. 0x00000 */
    bls_ota_clearNewFwDataArea();
    bls_ota_registerStartCmdCb(on_ota_start);
    /* Standard sind 30 s fuer das ganze Update, zu kurz bei Flusskontrolle je
     * Paket (~3 min). Grenze: Mikrosekunden x 16 muss in 32 Bit passen. */
    bls_ota_setTimeout(250 * 1000 * 1000);

    bls_pm_setSuspendMask(SUSPEND_ADV | DEEPSLEEP_RETENTION_ADV | SUSPEND_CONN | DEEPSLEEP_RETENTION_CONN);
    blc_pm_setDeepsleepRetentionThreshold(95, 95);
    blc_pm_setDeepsleepRetentionEarlyWakeupTiming(240);
    blc_pm_setDeepsleepRetentionType(DEEPSLEEP_MODE_RET_SRAM_LOW32K);
}

static void user_init_normal(void)
{
    random_generator_init();
    img_init();
    vbat_mv = battery_mv();

    /* Name/MAC werden fuer das Statusbild gebraucht, daher BLE zuerst
     * vorbereiten, Werbung aber erst nach dem Zeichnen einschalten. */
    ble_init();
    bls_ll_setAdvEnable(0);

    led_set(PIN_LED_GREEN, 1);             /* Lebenszeichen nach dem Einschalten */
    sleep_us(100 * 1000);
    led_set(PIN_LED_GREEN, 0);

    redraw(img_valid());

    minute_tick = clock_time();
    update_status();
    bls_ll_setAdvEnable(1);
}

static void user_init_deep_retention(void)
{
    blc_ll_initBasicMCU();
    set_rf_power(0, 0, 0);
    blc_ll_recoverDeepRetention();
}

static void main_loop(void)
{
    blt_sdk_main_loop();

    if (img_reply_pending) {
        if (connected) {
            img_flush_reply();
        } else {
            img_drop_replies();
        }
    }

    /* Minutenzaehler und Batteriemessung */
    if (clock_time() - minute_tick > 60 * CLOCK_16M_SYS_TIMER_CLK_1S) {
        minute_tick += 60 * CLOCK_16M_SYS_TIMER_CLK_1S;
        ++minutes;
        if ((u16)(minutes - vbat_minute) >= VBAT_INTERVAL_S / 60 && !connected) {
            vbat_minute = minutes;
            vbat_mv = battery_mv();
            update_status();
        }
    }

    if (connected && !ota_running &&
        clock_time_exceed(img_last_rx_tick, CONN_IDLE_TIMEOUT_S * 1000 * 1000)) {
        bls_ll_terminateConnection(HCI_ERR_REMOTE_USER_TERM_CONN);
    }

    if (img_reboot_pending || img_refresh_pending) {
        if (!pending_tick) {
            pending_tick = clock_time() | 1;
        }
        /* Antwort noch rausschicken lassen, dann trennen */
        if (connected) {
            if (!img_reply_pending && clock_time_exceed(pending_tick, 500 * 1000)) {
                bls_ll_terminateConnection(HCI_ERR_REMOTE_USER_TERM_CONN);
            }
        } else if (img_reboot_pending) {
            start_reboot();
        } else {
            bls_ll_setAdvEnable(0);
            if (img_save_pending) {
                img_save_to_flash();
            }
            if (img_valid()) {
                redraw(1);
            } else {
                refresh_failed = 1;
            }
            img_refresh_pending = 0;
            pending_tick = 0;
            update_status();
            bls_ll_setAdvEnable(1);
        }
        bls_pm_setSuspendMask(SUSPEND_DISABLE);
        return;
    }

    if (img_upload_active || img_reply_pending) {
        bls_pm_setSuspendMask(SUSPEND_ADV | SUSPEND_CONN);   /* RAM-Puffer behalten */
    } else {
        bls_pm_setSuspendMask(SUSPEND_ADV | DEEPSLEEP_RETENTION_ADV | SUSPEND_CONN | DEEPSLEEP_RETENTION_CONN);
    }
}

_attribute_ram_code_ int main(void)
{
    blc_pm_select_internal_32k_crystal();
    bls_ota_set_fwSize_and_fwBootAddr(OTA_FW_SIZE_K, OTA_BOOT_ADDR);
    cpu_wakeup_init();
    int retention = pm_is_MCU_deepRetentionWakeup();
    rf_drv_init(RF_MODE_BLE_1M);
    board_gpio_init();
    if (!retention) {
        board_gpio_sleep();               /* analoge Pulls, halten im Deep Sleep */
    }
    clock_init(SYS_CLK_24M_Crystal);
    blc_app_loadCustomizedParameters();

    if (retention) {
        user_init_deep_retention();
    } else {
        user_init_normal();
    }
    irq_enable();
    while (1) {
        main_loop();
    }
    return 0;
}
