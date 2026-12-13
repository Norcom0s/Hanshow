/*
 * Hanshow Nebular 350R-N (TLSR825x / "HS9118") - Display-Diagnose v2
 *
 * Laeuft komplett im SRAM (RAM-Boot ueber SWS), schreibt nichts in den Flash.
 *
 * Erkenntnis aus v1 (main_v1_ssd.c): BUSY (PA1) ist waehrend des
 * Hardware-Resets LOW und danach HIGH, und bleibt nach 0x12 HIGH. Das passt
 * zu einem Controller der UC81xx/JD79xx-Familie (BUSY_N: low = beschaeftigt),
 * nicht zu SSD168x (high = beschaeftigt).
 *
 * v2 misst die BUSY-Zeiten, liest Kennungsregister beider Familien aus und
 * versucht dann einen Bildaufbau im UC-Stil (0x04 PON, 0x10/0x13, 0x12 DRF).
 * Alles landet im DIAG-Block bei 0x84F800 (per SWS lesbar).
 *
 * Pins (E3HG, aus niruvibes/nebular-rs, MIT):
 *   EPD RESET PD4, DC PD7, BUSY PA1, CS PB4, CLK PB5, MOSI/SDA PB6,
 *   EPD-Versorgung PC5 (low = an), LED rot PD2, gruen PD3 (low = an), UART TX PB1.
 *
 * LED: rot = laeuft, gruen = fertig.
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

/* ---------- Diagnose-Block ---------- */

#define DIAG ((volatile uint8_t *)0x84f800u)
enum {
    D_MAGIC = 0x00,     /* "DIA2" */
    D_STAGE = 0x04,     /* aktuelle Stufe, 9 = fertig */
    D_CLK66 = 0x05,
    D_SWSB2 = 0x06,
    D_RST_MS = 0x08,    /* u16: ms bis BUSY nach Reset-Freigabe high ist */
    D_PON_MS = 0x0a,    /* u16: ms nach 0x04 (Power on) */
    D_DRF_MS = 0x0c,    /* u16: ms nach 0x12 (Refresh) */
    D_POF_MS = 0x0e,    /* u16: ms nach 0x02 (Power off) */
    D_SEEN = 0x10,      /* Bits: 1 Reset-low, 2 PON-low, 4 DRF-low, 8 POF-low gesehen */
    D_BUSY_IDLE = 0x11, /* BUSY-Pegel vor dem ersten Befehl */
    D_RD70 = 0x20,      /* 8 Bytes: UC REV (0x70) */
    D_RD71 = 0x28,      /* 4 Bytes: UC FLG (0x71) vor PON */
    D_RD71B = 0x2c,     /* 4 Bytes: UC FLG (0x71) nach PON */
    D_RD2F = 0x30,      /* 4 Bytes: SSD Status (0x2F) */
    D_RD2E = 0x34,      /* 10 Bytes: SSD User-ID (0x2E) */
    D_RD40 = 0x40,      /* 4 Bytes: UC Temperatur (0x40) */
    D_RD11 = 0x44,      /* 4 Bytes: 0x11 */
    D_END = 0x60
};

static uint8_t clk66_orig;
static uint8_t swsb2_orig;
static uint8_t tx_index;

/* ---------- Grundfunktionen ---------- */

static void delay_cycles(uint32_t n)
{
    while (n--) {
        __asm__ volatile("tnop");
    }
}

static uint32_t now(void)
{
    return reg_tmr0_tick;
}

static uint32_t ms_since(uint32_t start)
{
    uint32_t ticks = now() - start;
    uint32_t ms = 0;
    while (ticks >= TICKS_PER_MS) {   /* keine Division (kein __udivsi3) */
        ticks -= TICKS_PER_MS;
        ++ms;
    }
    return ms;
}

static void delay_ms(uint32_t ms)
{
    uint32_t start = now();
    while ((uint32_t)(now() - start) < ms * TICKS_PER_MS) {}
}

static uint8_t analog_read(uint8_t addr)
{
    while (reg_ana_ctrl & FLD_ANA_BUSY) {}
    reg_ana_addr = addr;
    reg_ana_ctrl = FLD_ANA_START;
    while (reg_ana_ctrl & FLD_ANA_BUSY) {}
    uint8_t value = reg_ana_data;
    reg_ana_ctrl = 0;
    return value;
}

static void analog_write(uint8_t addr, uint8_t value)
{
    while (reg_ana_ctrl & FLD_ANA_BUSY) {}
    reg_ana_addr = addr;
    reg_ana_data = value;
    reg_ana_ctrl = FLD_ANA_START | FLD_ANA_RW;
    while (reg_ana_ctrl & FLD_ANA_BUSY) {}
    reg_ana_ctrl = 0;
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

static void put16(unsigned int off, uint32_t v)
{
    if (v > 0xffff) {
        v = 0xffff;
    }
    DIAG[off] = v & 0xff;
    DIAG[off + 1] = v >> 8;
}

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

static void board_init(void)
{
    reg_irq_en = 0;
    reg_rst_clk = 0xff000000;
    reg_clk_en = 0xffff;
    WATCHDOG_DISABLE;
    reg_dma_chn_en = 0;
    reg_clk_sel = 0x86;          /* 24 MHz */

    reg_tmr0_capt = 0xffffffffu;
    reg_tmr0_tick = 0;
    reg_tmr_ctrl8 = FLD_TMR0_EN;

    reg_rst0 |= FLD_RST0_UART;
    reg_rst0 &= ~FLD_RST0_UART;
    reg_uart_clk_div = 0x8003;
    reg_uart_ctrl0 = 12;
    reg_uart_ctrl2 = 0;
    reg_gpio_out(GPIO_PB1) = 2;
    reg_gpio_oen(GPIO_PB1) = 0xfd;
    reg_gpio_func(GPIO_PB1) = 0xfd;
    reg_mux_func_b1 = (reg_mux_func_b1 & 0xf3) | 4;

    pin_output(LED_RED, false);  /* rot an: laeuft */
    pin_output(LED_GREEN, true);
}

/* ---------- Display: Software-SPI, 3-Draht-Lesen ueber SDA ---------- */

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

static uint8_t epd_read(void)
{
    uint8_t value = 0;
    uint8_t mask = EPD_MOSI & 0xff;
    reg_gpio_oen(EPD_MOSI) |= mask;
    analog_write(AREG_GPIO_PB_IE, analog_read(AREG_GPIO_PB_IE) | mask);
    pin_write(EPD_DC, true);
    pin_write(EPD_CS, false);
    for (unsigned int i = 0; i < 8; ++i) {
        pin_write(EPD_CLK, false);
        delay_cycles(8);
        pin_write(EPD_CLK, true);
        delay_cycles(8);
        value = (value << 1) | !!(reg_gpio_in(EPD_MOSI) & mask);
    }
    pin_write(EPD_CS, true);
    analog_write(AREG_GPIO_PB_IE, analog_read(AREG_GPIO_PB_IE) & (uint8_t)~mask);
    reg_gpio_oen(EPD_MOSI) &= (uint8_t)~mask;
    return value;
}

static void read_reg(uint8_t command, unsigned int off, unsigned int n)
{
    cmd(command);
    for (unsigned int i = 0; i < n; ++i) {
        DIAG[off + i] = epd_read();
    }
}

static bool busy_high(void)
{
    return (reg_gpio_in(EPD_BUSY) & (EPD_BUSY & 0xff)) != 0;
}

/*
 * UC-Stil: BUSY low = beschaeftigt. Wartet bis BUSY wieder high ist und
 * liefert die Zeit in ms. *seen_low wird gesetzt, wenn BUSY low war.
 * War BUSY nach 50 ms noch nie low, wird abgebrochen.
 */
static uint32_t wait_ready_uc(uint32_t timeout_ms, bool *seen_low)
{
    uint32_t start = now();
    *seen_low = false;
    while ((uint32_t)(now() - start) < timeout_ms * TICKS_PER_MS) {
        if (!busy_high()) {
            *seen_low = true;
        } else if (*seen_low) {
            break;
        } else if ((uint32_t)(now() - start) > 50 * TICKS_PER_MS) {
            break;
        }
    }
    return ms_since(start);
}

static uint8_t pattern(unsigned int row, unsigned int col, bool red_plane)
{
    unsigned int band = row >> 7;   /* 384 / 3 = 128 Zeilen pro Balken */
    if (band == 0) {
        bool marker = row < 32 && col < 4;   /* Markierung am Ursprung */
        return red_plane ? 0x00 : (marker ? 0xff : 0x00);
    }
    if (band == 1) {
        return 0xff;
    }
    return red_plane ? 0x00 : 0xff;
}

static void write_plane(uint8_t command, bool red_plane)
{
    cmd(command);
    for (unsigned int row = 0; row < ROWS; ++row) {
        for (unsigned int col = 0; col < COL_BYTES; ++col) {
            dat(pattern(row, col, red_plane));
        }
    }
}

static void stage(uint8_t s)
{
    DIAG[D_STAGE] = s;
}

int main(void)
{
    clk66_orig = reg_clk_sel;
    swsb2_orig = reg_swire_clk_div;
    for (unsigned int i = 0; i < D_END; ++i) {
        DIAG[i] = 0;
    }
    DIAG[0] = 'D';
    DIAG[1] = 'I';
    DIAG[2] = 'A';
    DIAG[3] = '2';
    DIAG[D_CLK66] = clk66_orig;
    DIAG[D_SWSB2] = swsb2_orig;
    stage(1);
    board_init();
    uart_puts("\r\nHSTEST2 Display-Diagnose\r\n");

    pin_output(EPD_RESET, true);
    pin_output(EPD_DC, true);
    pin_output(EPD_CS, true);
    pin_output(EPD_CLK, true);
    pin_output(EPD_MOSI, false);
    reg_gpio_func(EPD_BUSY) |= EPD_BUSY & 0xff;
    reg_gpio_oen(EPD_BUSY) |= EPD_BUSY & 0xff;
    reg_gpio_pa_ie |= EPD_BUSY & 0xff;

    pin_output(EPD_POWER, false);    /* Displayversorgung an */
    delay_ms(10);

    /* Hardware-Reset, danach BUSY-Zeit messen */
    stage(2);
    bool seen;
    pin_write(EPD_RESET, false);
    delay_ms(10);
    pin_write(EPD_RESET, true);
    put16(D_RST_MS, wait_ready_uc(1000, &seen));
    if (seen) {
        DIAG[D_SEEN] |= 1;
    }
    delay_ms(10);
    DIAG[D_BUSY_IDLE] = busy_high();

    /* Kennungen lesen */
    stage(3);
    read_reg(0x70, D_RD70, 8);
    read_reg(0x71, D_RD71, 4);
    read_reg(0x2f, D_RD2F, 4);
    read_reg(0x2e, D_RD2E, 10);
    read_reg(0x11, D_RD11, 4);

    /* UC: Power on */
    stage(4);
    cmd(0x04);
    put16(D_PON_MS, wait_ready_uc(3000, &seen));
    if (seen) {
        DIAG[D_SEEN] |= 2;
    }
    read_reg(0x71, D_RD71B, 4);
    read_reg(0x40, D_RD40, 4);

    /* UC: Bilddaten schreiben und Refresh */
    stage(5);
    write_plane(0x10, false);        /* DTM1: Schwarz/Weiss */
    write_plane(0x13, true);         /* DTM2: Rot */
    stage(6);
    cmd(0x12);                       /* DRF */
    put16(D_DRF_MS, wait_ready_uc(45000, &seen));
    if (seen) {
        DIAG[D_SEEN] |= 4;
    }

    /* Power off und Deep Sleep */
    stage(7);
    cmd(0x02);
    put16(D_POF_MS, wait_ready_uc(3000, &seen));
    if (seen) {
        DIAG[D_SEEN] |= 8;
    }
    cmd(0x07);
    dat(0xa5);
    delay_ms(10);
    pin_write(EPD_POWER, true);      /* Versorgung aus */

    stage(9);
    uart_puts("FERTIG\r\n");
    pin_write(LED_RED, true);
    pin_write(LED_GREEN, false);     /* gruen an: fertig */
    reg_swire_clk_div = swsb2_orig;  /* SWS fuer den PC-Reader wiederherstellen */
    reg_clk_sel = clk66_orig;
    for (;;) {}
}
