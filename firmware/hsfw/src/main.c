/*
 * Hanshow Nebular 350R-N - eigene Firmware, Stufe 1:
 * Display-Treiber mit Framebuffer und Deep Sleep, startet aus dem Flash.
 *
 * Ablauf:
 *   Einschalten -> Bild zeichnen -> Display aus -> Deep Sleep
 *   -> Timer-Wecker (je max. 240 s, Kette bis UPDATE_INTERVAL_S erreicht)
 *   -> Bild neu zeichnen -> ...
 * Zwischen den Bildern laeuft nur der 32-kHz-RC-Timer. Kurze Zwischen-Wecker
 * schlafen sofort weiter (wenige ms wach).
 *
 * Zustand ueber den Deep Sleep in analogen Registern (bleiben im Deep Sleep
 * erhalten, werden bei Reset-Pin, Watchdog und Stromausfall geloescht).
 */
#include "tl_common.h"
#include "drivers.h"
#include "app_config.h"
#include "board.h"
#include "epd.h"
#include "fb.h"

#define AREG_HOPS    0x35   /* verbleibende Schlafabschnitte bis zum naechsten Bild */
#define AREG_DRF     0x36   /* letzte Refresh-Dauer in 0,1 s */
#define AREG_COUNT_L 0x37   /* Bildzaehler */
#define AREG_COUNT_H 0x38
#define AREG_MAGIC   0x39
#define STATE_MAGIC  0xa5

#define HOPS ((UPDATE_INTERVAL_S + MAX_HOP_S - 1) / MAX_HOP_S)
#define HOP_S (UPDATE_INTERVAL_S / HOPS)

#define VBAT_MIN_MV 2100    /* darunter kein Refresh mehr (schuetzt die Batterie) */

_attribute_ram_code_ void irq_handler(void)
{
}

static void deep_sleep_s(u32 seconds)
{
    cpu_sleep_wakeup(DEEPSLEEP_MODE, PM_WAKEUP_TIMER,
                     clock_time() + seconds * CLOCK_16M_SYS_TIMER_CLK_1S);
    /* kommt nicht zurueck; falls doch: Neustart */
    start_reboot();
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

/* ---- kleine Textformatierung ohne printf ---- */

static char *put_str(char *p, const char *s)
{
    while (*s) {
        *p++ = *s++;
    }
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

/* v in Hundertsteln/Zehnteln als "x,yy" */
static char *put_fixed(char *p, u32 v, u32 div, int decimals)
{
    p = put_uint(p, v / div);
    *p++ = ',';
    u32 frac = v % div;
    if (decimals == 2 && frac < 10) {
        *p++ = '0';
    }
    return put_uint(p, frac);
}

static void draw_screen(u32 count, u16 vbat, int cold_start, u8 last_drf)
{
    char line[48];
    char *p;

    fb_clear(WHITE);

    /* Kopfzeile rot */
    fb_rect(0, 0, FB_W, 50, RED);
    const char *title = "HANSHOW 350R-N";
    fb_text((FB_W - fb_text_width(title, 2)) / 2, 3, title, WHITE, 2);

    p = put_str(line, "Eigene Firmware v");
    put_str(p, FW_VERSION);
    fb_text(8, 58, line, BLACK, 1);

    p = put_str(line, "Bild Nr. ");
    put_uint(p, count);
    fb_text(8, 82, line, BLACK, 1);

    p = put_str(line, "Batterie: ");
    p = put_fixed(p, vbat / 10, 100, 2);
    put_str(p, " V");
    fb_text(8, 106, line, vbat < 2400 ? RED : BLACK, 1);

    if (cold_start) {
        put_str(line, "Start: Einschalten");
    } else {
        p = put_str(line, "Start: Timer");
        if (last_drf) {
            p = put_str(p, ", Refresh ");
            p = put_fixed(p, last_drf, 10, 1);
            put_str(p, " s");
        }
    }
    fb_text(8, 130, line, BLACK, 1);

    p = put_str(line, "Nächstes Bild in ");
    p = put_uint(p, (HOPS * HOP_S + 30) / 60);
    put_str(p, " min");
    fb_text(8, 154, line, BLACK, 1);

    /* Orientierungsmarke unten rechts */
    fb_rect(FB_W - 16, FB_H - 16, 12, 12, RED);
    fb_frame(0, 0, FB_W, FB_H, 1, BLACK);
}

_attribute_ram_code_ int main(void)
{
    blc_pm_select_internal_32k_crystal();
    cpu_wakeup_init();

    int cold_start = analog_read(AREG_MAGIC) != STATE_MAGIC;
    if (!cold_start) {
        u8 hops = analog_read(AREG_HOPS);
        if (hops > 1) {
            analog_write(AREG_HOPS, hops - 1);
            deep_sleep_s(HOP_S);           /* sofort weiterschlafen */
        }
    } else {
        analog_write(AREG_COUNT_L, 0);
        analog_write(AREG_COUNT_H, 0);
        analog_write(AREG_DRF, 0);
    }

    clock_init(SYS_CLK_24M_Crystal);
    board_gpio_init();
    if (cold_start) {
        led_set(PIN_LED_GREEN, 1);         /* kurzes Lebenszeichen nach dem Einschalten */
        sleep_us(100 * 1000);
        led_set(PIN_LED_GREEN, 0);
    }

    u32 count = analog_read(AREG_COUNT_L) | (analog_read(AREG_COUNT_H) << 8);
    count = (count + 1) & 0xffff;
    analog_write(AREG_COUNT_L, count & 0xff);
    analog_write(AREG_COUNT_H, count >> 8);

    u16 vbat = battery_mv();
    if (vbat == 0 || vbat >= VBAT_MIN_MV) {
        draw_screen(count, vbat, cold_start, analog_read(AREG_DRF));
        epd_result_t res;
        epd_show(fb_bw, fb_red, &res);
        if (!res.ok) {
            led_set(PIN_LED_RED, 1);       /* Fehler: kurz rot */
            sleep_us(300 * 1000);
            led_set(PIN_LED_RED, 0);
        }
        u32 drf = res.ok ? (res.drf_ms + 50) / 100 : 0;
        analog_write(AREG_DRF, drf > 255 ? 255 : drf);
    }

    analog_write(AREG_HOPS, HOPS);
    analog_write(AREG_MAGIC, STATE_MAGIC);
    board_gpio_sleep();
    deep_sleep_s(HOP_S);
    return 0;
}
