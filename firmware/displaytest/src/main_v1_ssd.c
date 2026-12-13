/*
 * Hanshow Nebular 350R-N (TLSR825x / "HS9118") - Display-Testfirmware
 *
 * Laeuft komplett im SRAM (RAM-Boot ueber SWS), schreibt nichts in den Flash.
 * Zeichnet drei Querbalken: schwarz, rot, weiss. Oben links im schwarzen
 * Balken sitzt ein weisses Quadrat, damit man den Ursprung (0,0) erkennt.
 *
 * Pinbelegung (aus niruvibes/nebular-rs, MIT, Hardware-Revision E3HG):
 *   EPD RESET PD4, DC PD7, BUSY PA1, CS PB4, CLK PB5, MOSI PB6,
 *   EPD-Versorgung PC5 (low = an), LED rot PD2, LED gruen PD3 (low = an)
 *   UART TX PB1 (TX-Pad), 460800 8N1
 * Controller: SSD1685-Familie, 184 x 384, Schwarz/Weiss/Rot.
 *
 * LED-Status: rot = laeuft, gruen = fertig, rot blinkend = Fehler (BUSY-Timeout).
 */
#include "tlsr825x.h"

#define LED_RED GPIO_PD2
#define LED_GREEN GPIO_PD3
#define EPD_RESET GPIO_PD4
#define EPD_DC GPIO_PD7
#define EPD_BUSY GPIO_PA1
#define EPD_CS GPIO_PB4
#define EPD_CLK GPIO_PB5
#define EPD_MOSI GPIO_PB6
#define EPD_POWER GPIO_PC5

enum {
    COL_BYTES = 23,   /* 184 Pixel / 8 */
    ROWS = 384,
    TICKS_PER_MS = 24000
};

/* ---------- Grundfunktionen ---------- */

static void delay_cycles(uint32_t n)
{
    while (n--) {
        __asm__ volatile("tnop");
    }
}

static void delay_ms(uint32_t ms)
{
    uint32_t start = reg_tmr0_tick;
    while ((uint32_t)(reg_tmr0_tick - start) < ms * TICKS_PER_MS) {}
}

static void pin_write(unsigned int pin, bool high)
{
    uint8_t mask = pin & 0xff;
    if (high) {
        reg_gpio_out(pin) |= mask;
    } else {
        reg_gpio_out(pin) &= (uint8_t)~mask;
    }
}

static void pin_output(unsigned int pin, bool high)
{
    uint8_t mask = pin & 0xff;
    pin_write(pin, high);
    reg_gpio_func(pin) |= mask;
    reg_gpio_oen(pin) &= (uint8_t)~mask;
}

static uint8_t tx_index;

/* Diagnose-Block an fester SRAM-Adresse, per SWS lesbar (oberhalb des Stacks). */
#define DIAG ((volatile uint8_t *)0x84f800u)
enum {
    DIAG_MAGIC = 0x00,  /* "DIAG" */
    DIAG_STAGE = 0x04,  /* 1 = Init laeuft, 2 = BUSY-Timeout Init, 3 = Bild schreiben, 4 = Refresh, 5 = BUSY-Timeout Refresh, 9 = fertig */
    DIAG_CLK66 = 0x05,  /* urspruenglicher Wert von 0x66 */
    DIAG_SWSB2 = 0x06,  /* urspruenglicher Wert von 0xB2 */
    DIAG_SNAP = 0x10,   /* 8 Schnappschuesse x 8 Bytes: PA,PB,PC,PD,PE-Eingaenge, BUSY, 0, Index */
    DIAG_TOGGLE = 0x50  /* 5 Bytes: Bits, die sich in PA..PE waehrend des Wartens geaendert haben */
};
static uint8_t snap_count;
static uint8_t clk66_orig;
static uint8_t swsb2_orig;

static void uart_putc(char c)
{
    while ((reg_uart_buf_cnt >> 4) > 7) {}
    reg_uart_data_buf(tx_index) = (uint8_t)c;
    tx_index = (tx_index + 1) & 3;
}

static void uart_puts(const char *s)
{
    while (*s) {
        uart_putc(*s++);
    }
}

static void uart_hex8(uint8_t v)
{
    static const char hex[] = "0123456789ABCDEF";
    uart_putc(hex[v >> 4]);
    uart_putc(hex[v & 15]);
}

static void board_init(void)
{
    reg_irq_en = 0;
    reg_rst_clk = 0xff000000;
    reg_clk_en = 0xffff;
    WATCHDOG_DISABLE;
    reg_dma_chn_en = 0;
    reg_clk_sel = 0x86;          /* 24 MHz */
    reg_swire_clk_div = 55;      /* SWS bleibt fuer den PC erreichbar */
    reg_swire_id = 0;

    reg_tmr0_capt = 0xffffffffu;
    reg_tmr0_tick = 0;
    reg_tmr_ctrl8 = FLD_TMR0_EN;

    /* UART auf PB1 (TX-Pad), 460800 Baud */
    reg_rst0 |= FLD_RST0_UART;
    reg_rst0 &= ~FLD_RST0_UART;
    reg_uart_clk_div = 0x8003;
    reg_uart_ctrl0 = 12;
    reg_uart_ctrl2 = 0;
    reg_gpio_out(GPIO_PB1) = 2;
    reg_gpio_oen(GPIO_PB1) = 0xfd;
    reg_gpio_func(GPIO_PB1) = 0xfd;
    reg_mux_func_b1 = (reg_mux_func_b1 & 0xf3) | 4;

    pin_output(LED_RED, false);  /* rot an: Firmware laeuft */
    pin_output(LED_GREEN, true);
}

/* ---------- Display (Software-SPI, 3/4-Draht mit DC) ---------- */

static void epd_byte(uint8_t value, bool data)
{
    pin_write(EPD_DC, data);
    pin_write(EPD_CS, false);
    for (unsigned int i = 0; i < 8; ++i) {
        pin_write(EPD_CLK, false);
        pin_write(EPD_MOSI, value & 0x80);
        delay_cycles(2);
        pin_write(EPD_CLK, true);
        delay_cycles(2);
        value <<= 1;
    }
    pin_write(EPD_CS, true);
}

static void cmd(uint8_t v) { epd_byte(v, false); }
static void dat(uint8_t v) { epd_byte(v, true); }

static bool busy(void)
{
    return (reg_gpio_in(EPD_BUSY) & (EPD_BUSY & 0xff)) != 0;
}

static uint8_t port_in(unsigned int port)
{
    return REG_ADDR8(0x580 + 8 * port);
}

static void snapshot(void)
{
    if (snap_count >= 8) {
        return;
    }
    volatile uint8_t *p = DIAG + DIAG_SNAP + 8 * snap_count;
    for (unsigned int i = 0; i < 5; ++i) {
        p[i] = port_in(i);
    }
    p[5] = busy();
    p[6] = 0;
    p[7] = snap_count;
    ++snap_count;
}

/* BUSY ist high, solange der Controller arbeitet. */
static bool wait_idle(uint32_t timeout_ms, bool seen_busy)
{
    uint32_t start = reg_tmr0_tick;
    uint8_t first[5];
    for (unsigned int i = 0; i < 5; ++i) {
        first[i] = port_in(i);
    }
    while ((uint32_t)(reg_tmr0_tick - start) < timeout_ms * TICKS_PER_MS) {
        for (unsigned int i = 0; i < 5; ++i) {
            DIAG[DIAG_TOGGLE + i] |= port_in(i) ^ first[i];
        }
        if (busy()) {
            seen_busy = true;
        } else if (seen_busy) {
            return true;
        }
    }
    return false;
}

static bool epd_init(void)
{
    pin_output(EPD_RESET, true);
    pin_output(EPD_DC, true);
    pin_output(EPD_CS, true);
    pin_output(EPD_CLK, true);
    pin_output(EPD_MOSI, false);
    reg_gpio_func(EPD_BUSY) |= EPD_BUSY & 0xff;
    reg_gpio_oen(EPD_BUSY) |= EPD_BUSY & 0xff;
    reg_gpio_pa_ie |= EPD_BUSY & 0xff;
    snapshot();                      /* 0: vor Displayversorgung */

    pin_output(EPD_POWER, false);    /* Displayversorgung an */
    delay_ms(10);
    snapshot();                      /* 1: Versorgung an */
    pin_write(EPD_RESET, false);
    delay_ms(10);
    snapshot();                      /* 2: Reset aktiv */
    pin_write(EPD_RESET, true);
    delay_ms(20);
    snapshot();                      /* 3: Reset losgelassen */

    cmd(0x12);                       /* Software-Reset */
    snapshot();                      /* 4: direkt nach 0x12 */
    delay_ms(20);
    snapshot();                      /* 5: 20 ms nach 0x12 */
    if (!wait_idle(2000, true)) {
        snapshot();                  /* 6: nach Timeout */
        return false;
    }
    snapshot();                      /* 6: nach Init-Reset */
    cmd(0x3c); dat(0x05);            /* Border */
    cmd(0x18); dat(0x80);            /* interner Temperatursensor */
    cmd(0x22); dat(0xb1);            /* Temperatur + LUT aus OTP laden */
    cmd(0x20);
    delay_ms(20);
    if (!wait_idle(2000, true)) {
        return false;
    }
    cmd(0x21); dat(0x08); dat(0x00);
    cmd(0x11); dat(0x03);            /* X+, Y+ */
    cmd(0x44); dat(1); dat(COL_BYTES);           /* X-Fenster */
    cmd(0x45); dat(0); dat(0); dat((ROWS - 1) & 0xff); dat((ROWS - 1) >> 8);
    return true;
}

static void set_cursor(void)
{
    cmd(0x4e); dat(1);
    cmd(0x4f); dat(0); dat(0);
}

/* Band: 0 = schwarz, 1 = rot, 2 = weiss. bw: 1 = weiss, red: 1 = rot. */
static uint8_t pattern(unsigned int row, unsigned int col, bool red_plane)
{
    unsigned int band = row >> 7;   /* 384 / 3 = 128 Zeilen pro Balken */
    if (band == 0) {
        bool marker = row < 32 && col < 4;   /* weisses Quadrat am Ursprung */
        return red_plane ? 0x00 : (marker ? 0xff : 0x00);
    }
    if (band == 1) {
        return red_plane ? 0xff : 0xff;
    }
    return red_plane ? 0x00 : 0xff;
}

static void write_plane(uint8_t command, bool red_plane)
{
    set_cursor();
    cmd(command);
    for (unsigned int row = 0; row < ROWS; ++row) {
        for (unsigned int col = 0; col < COL_BYTES; ++col) {
            dat(pattern(row, col, red_plane));
        }
    }
}

static bool epd_refresh(void)
{
    cmd(0x22); dat(0xc7);
    cmd(0x20);
    return wait_idle(45000, false);
}

static void epd_sleep(void)
{
    cmd(0x10); dat(0x01);            /* Deep Sleep */
    delay_ms(10);
    pin_write(EPD_RESET, false);
    pin_write(EPD_DC, false);
    pin_write(EPD_CS, false);
    pin_write(EPD_CLK, false);
    pin_write(EPD_MOSI, false);
    pin_write(EPD_POWER, true);      /* Versorgung aus */
}

/* Takt und SWS-Teiler zuruecksetzen, damit der PC-Reader wieder lesen kann. */
static void restore_sws(void)
{
    reg_swire_clk_div = swsb2_orig;
    reg_clk_sel = clk66_orig;
}

/* Blinkcode: n-mal rot, Pause. Laeuft auf dem Ursprungstakt, Tempo daher nur ungefaehr. */
static void fail(const char *why, uint8_t stage)
{
    DIAG[DIAG_STAGE] = stage;
    uart_puts("FEHLER: ");
    uart_puts(why);
    uart_puts("\r\n");
    pin_write(LED_GREEN, true);
    pin_write(LED_RED, true);
    restore_sws();
    for (;;) {
        for (uint8_t i = 0; i < stage; ++i) {
            pin_write(LED_RED, false);
            delay_cycles(400000);
            pin_write(LED_RED, true);
            delay_cycles(400000);
        }
        delay_cycles(2000000);
    }
}

int main(void)
{
    clk66_orig = reg_clk_sel;
    swsb2_orig = reg_swire_clk_div;
    for (unsigned int i = 0; i < 0x60; ++i) {
        DIAG[i] = 0;
    }
    DIAG[DIAG_MAGIC] = 'D';
    DIAG[DIAG_MAGIC + 1] = 'I';
    DIAG[DIAG_MAGIC + 2] = 'A';
    DIAG[DIAG_MAGIC + 3] = 'G';
    DIAG[DIAG_CLK66] = clk66_orig;
    DIAG[DIAG_SWSB2] = swsb2_orig;
    DIAG[DIAG_STAGE] = 1;
    board_init();
    uart_puts("\r\nHSTEST1 Display-Test\r\nChip-ID ");
    for (unsigned int i = 0; i < 4; ++i) {
        uart_hex8(reg_chip_id_byte(i));
    }
    uart_puts("\r\n");

    if (!epd_init()) {
        fail("BUSY nach Init", 2);
    }
    uart_puts("Init OK, schreibe Bild\r\n");
    DIAG[DIAG_STAGE] = 3;
    write_plane(0x24, false);        /* Schwarz/Weiss-RAM */
    write_plane(0x26, true);         /* Rot-RAM */
    uart_puts("Refresh...\r\n");
    DIAG[DIAG_STAGE] = 4;
    if (!epd_refresh()) {
        snapshot();
        fail("BUSY beim Refresh", 5);
    }
    snapshot();
    epd_sleep();
    uart_puts("FERTIG\r\n");

    pin_write(LED_RED, true);
    pin_write(LED_GREEN, false);     /* gruen an: fertig */
    DIAG[DIAG_STAGE] = 9;
    restore_sws();
    for (;;) {}
}
