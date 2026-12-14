#include "epd.h"
#include "board.h"
#include "app_config.h"

#ifndef EPD_WAIT_SUSPEND
#define EPD_WAIT_SUSPEND 1   /* waehrend des Refreshs im Suspend auf BUSY warten */
#endif

static inline void spi_delay(void)
{
    __asm__ volatile("tnop; tnop; tnop; tnop; tnop; tnop; tnop; tnop");
}

static void epd_byte(u8 v, int data)
{
    gpio_write(PIN_EPD_DC, data);
    gpio_write(PIN_EPD_CS, 0);
    for (int i = 0; i < 8; ++i) {
        gpio_write(PIN_EPD_CLK, 0);
        gpio_write(PIN_EPD_SDA, v & 0x80);
        spi_delay();
        gpio_write(PIN_EPD_CLK, 1);
        spi_delay();
        v <<= 1;
    }
    gpio_write(PIN_EPD_CS, 1);
}

static void cmd(u8 v) { epd_byte(v, 0); }
static void dat(u8 v) { epd_byte(v, 1); }

static int busy(void)
{
    return gpio_read(PIN_EPD_BUSY) == 0;
}

/* Wartet bis BUSY high ist. Liefert die Wartezeit in ms, 0xffff bei Timeout. */
static u32 wait_ready(u32 timeout_ms)
{
    u32 start = clock_time();
    sleep_us(200);   /* der Controller zieht BUSY erst kurz nach dem Befehl */
    while (busy()) {
        u32 elapsed = (clock_time() - start) / CLOCK_16M_SYS_TIMER_CLK_1MS;
        if (elapsed >= timeout_ms) {
            return 0xffff;
        }
#if EPD_WAIT_SUSPEND
        if (timeout_ms - elapsed > 600) {
            /* Suspend: RAM und Register bleiben erhalten, CPU schlaeft, bis
             * BUSY high wird oder spaetestens nach 500 ms. */
            cpu_set_gpio_wakeup(PIN_EPD_BUSY, Level_High, 1);
            cpu_sleep_wakeup(SUSPEND_MODE, PM_WAKEUP_PAD | PM_WAKEUP_TIMER,
                             clock_time() + 500 * CLOCK_16M_SYS_TIMER_CLK_1MS);
            cpu_set_gpio_wakeup(PIN_EPD_BUSY, Level_High, 0);
            continue;
        }
#endif
        sleep_us(1000);
    }
    return (clock_time() - start) / CLOCK_16M_SYS_TIMER_CLK_1MS;
}

static void write_plane(u8 command, int plane, epd_src_t src)
{
    u8 buf[EPD_COL_BYTES * 8];
    cmd(command);
    for (int off = 0; off < EPD_PLANE_SIZE; off += sizeof(buf)) {
        int n = EPD_PLANE_SIZE - off;
        if (n > (int)sizeof(buf)) {
            n = sizeof(buf);
        }
        src(plane, off, buf, n);
        for (int i = 0; i < n; ++i) {
            dat(buf[i]);
        }
    }
}

static const u8 *ram_planes[2];

static void ram_src(int plane, u32 off, u8 *buf, int n)
{
    memcpy(buf, ram_planes[plane] + off, n);
}

void epd_show(const u8 *bw_plane, const u8 *red_plane, epd_result_t *res)
{
    ram_planes[0] = bw_plane;
    ram_planes[1] = red_plane;
    epd_show_src(ram_src, res);
}

void epd_show_src(epd_src_t src, epd_result_t *res)
{
    res->ok = 0;
    res->pon_ms = res->drf_ms = 0xffff;

    gpio_write(PIN_EPD_CS, 1);
    gpio_write(PIN_EPD_CLK, 1);
    gpio_write(PIN_EPD_RESET, 1);
    gpio_write(PIN_EPD_POWER, 0);     /* Versorgung an */
    sleep_us(10 * 1000);

    gpio_write(PIN_EPD_RESET, 0);
    sleep_us(10 * 1000);
    gpio_write(PIN_EPD_RESET, 1);
    if (wait_ready(1000) == 0xffff) {
        goto off;
    }

    cmd(0x04);                        /* PON */
    res->pon_ms = wait_ready(3000);
    if (res->pon_ms == 0xffff) {
        goto off;
    }

    write_plane(0x10, 0, src);        /* DTM1: Schwarz/Weiss */
    write_plane(0x13, 1, src);        /* DTM2: Rot */
    cmd(0x12);                        /* DRF */
    res->drf_ms = wait_ready(45000);

    cmd(0x02);                        /* POF */
    wait_ready(3000);
    cmd(0x07);                        /* Deep Sleep */
    dat(0xa5);
    res->ok = res->drf_ms != 0xffff;

off:
    sleep_us(2 * 1000);
    /* Alle Leitungen low, dann Versorgung aus, damit nichts zurueckspeist */
    gpio_write(PIN_EPD_CS, 0);
    gpio_write(PIN_EPD_CLK, 0);
    gpio_write(PIN_EPD_SDA, 0);
    gpio_write(PIN_EPD_DC, 0);
    gpio_write(PIN_EPD_RESET, 0);
    gpio_write(PIN_EPD_POWER, 1);
}
