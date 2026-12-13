/*
 * SWS-Flasher fuer Hanshow Nebular 350R-N (TLSR825x)
 *
 * Laeuft per RAM-Boot im SRAM. Der PC (tools/hs_flash.py) legt Daten ueber SWS
 * in den Puffer und gibt Befehle ueber eine Mailbox. Der Flasher prueft jede
 * Uebertragung mit CRC32, loescht/programmiert den SPI-Flash selbst und liest
 * zur Kontrolle zurueck. So schlagen die Bitfehler der SWS-Strecke nicht bis
 * in den Flash durch.
 *
 * Mailbox 0x84F800 (alle Werte little endian):
 *   +0x00 "HSFL"   bereit
 *   +0x04 cmd      vom PC zuletzt geschrieben; 0 = keiner
 *   +0x05 status   0 ok, 1 laeuft, >= 0x80 Fehler
 *   +0x06 seq      +1 nach jedem erledigten Befehl
 *   +0x08 addr     +0x0C len    +0x10 result
 *   +0x14 JEDEC-ID (3 Bytes) + Statusregister
 *   +0x18 crc32 ueber cmd, addr, len (Schutz gegen gekippte Parameter)
 *   +0x20 16 x crc32 je 256-Byte-Block des Puffers (Befehl BUFCRC)
 * Puffer 0x846000, 4096 Bytes.
 *
 * Flash-Zugriff ueber die MSPI-Register nach niruvibes/nebular-rs
 * (flash_store.c, MIT).
 */
#include "tlsr825x.h"

#define MB ((volatile uint8_t *)0x84f800u)
#define BUF ((volatile uint8_t *)0x846000u)
enum {
    BUF_SIZE = 4096,
    PAGE = 256,
    SECTOR = 4096,
    FLASH_LIMIT = 0x80000
};

enum {
    M_MAGIC = 0x00, M_CMD = 0x04, M_STATUS = 0x05, M_SEQ = 0x06,
    M_ADDR = 0x08, M_LEN = 0x0c, M_RESULT = 0x10, M_JEDEC = 0x14,
    M_PCRC = 0x18, M_BLKCRC = 0x20, M_END = 0x60
};

enum {
    CMD_ID = 1, CMD_BUFCRC = 2, CMD_ERASE = 3, CMD_PROGRAM = 4,
    CMD_FLASHCRC = 5, CMD_READ = 6
};

enum {
    ST_OK = 0, ST_BUSY = 1,
    ST_BAD_PARAM_CRC = 0x81, ST_BAD_ARG = 0x82, ST_SPI = 0x83,
    ST_ERASE_VERIFY = 0x84, ST_PROGRAM_VERIFY = 0x85, ST_TIMEOUT = 0x86,
    ST_UNKNOWN_CMD = 0x87, ST_NO_FLASH = 0x88
};

#define LED_RED GPIO_PD2
#define LED_GREEN GPIO_PD3

static void delay_cycles(uint32_t n)
{
    while (n--) {
        __asm__ volatile("tnop");
    }
}

static uint32_t get32(unsigned int off)
{
    return MB[off] | (MB[off + 1] << 8) | (MB[off + 2] << 16) | ((uint32_t)MB[off + 3] << 24);
}

static void put32(unsigned int off, uint32_t v)
{
    MB[off] = v;
    MB[off + 1] = v >> 8;
    MB[off + 2] = v >> 16;
    MB[off + 3] = v >> 24;
}

static uint32_t crc32_update(uint32_t crc, uint8_t b)
{
    crc ^= b;
    for (int k = 0; k < 8; ++k) {
        crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1)));
    }
    return crc;
}

static void pin_output(unsigned int pin, bool high)
{
    uint8_t mask = pin & 0xff;
    if (high) {
        reg_gpio_out(pin) |= mask;
    } else {
        reg_gpio_out(pin) &= (uint8_t)~mask;
    }
    reg_gpio_func(pin) |= mask;
    reg_gpio_oen(pin) &= (uint8_t)~mask;
}

/* ---------- SPI-Flash ueber MSPI ---------- */

static bool spi_wait(void)
{
    for (unsigned int i = 0; i < 4096; ++i) {
        if (!(reg_mspi_ctrl & FLD_MSPI_BUSY)) {
            return true;
        }
    }
    return false;
}

static bool spi_tx(uint8_t v)
{
    reg_mspi_data = v;
    return spi_wait();
}

static bool spi_begin(uint8_t command)
{
    reg_mspi_ctrl = 1;      /* CS high */
    delay_cycles(100);
    reg_mspi_ctrl = 0;      /* CS low */
    return spi_tx(command);
}

static void spi_end(void)
{
    reg_mspi_ctrl = 1;
}

static bool spi_rx(volatile uint8_t *data, uint32_t n)
{
    if (!spi_tx(0)) {
        return false;
    }
    reg_mspi_ctrl = 0x0a;   /* automatisch lesen, CS low */
    while (n--) {
        if (!spi_wait()) {
            return false;
        }
        *data++ = reg_mspi_data;
    }
    return spi_wait();
}

static bool spi_addr(uint32_t a)
{
    return spi_tx(a >> 16) && spi_tx(a >> 8) && spi_tx(a);
}

static bool flash_status(uint8_t *st)
{
    bool ok = spi_begin(0x05) && spi_rx(st, 1);
    spi_end();
    return ok;
}

static bool flash_read(uint32_t a, volatile uint8_t *data, uint32_t n)
{
    bool ok = spi_begin(0x03) && spi_addr(a) && spi_rx(data, n);
    spi_end();
    return ok;
}

static bool write_enable(void)
{
    uint8_t st;
    if (!flash_status(&st) || (st & 1)) {
        return false;
    }
    bool ok = spi_begin(0x06);
    spi_end();
    return ok && flash_status(&st) && (st & 3) == 2;
}

/* Wartet bis WIP = 0. max_polls Statusabfragen (~10 us je Abfrage). */
static bool wait_done(uint32_t max_polls)
{
    while (max_polls--) {
        uint8_t st;
        if (!flash_status(&st)) {
            return false;
        }
        if (!(st & 1)) {
            return true;
        }
        delay_cycles(200);
    }
    return false;
}

static uint8_t cmd_erase(uint32_t a)
{
    if ((a & (SECTOR - 1)) || a >= FLASH_LIMIT) {
        return ST_BAD_ARG;
    }
    if (!write_enable()) {
        return ST_SPI;
    }
    bool ok = spi_begin(0x20) && spi_addr(a);
    spi_end();
    if (!ok) {
        return ST_SPI;
    }
    if (!wait_done(400000)) {
        return ST_TIMEOUT;
    }
    /* Leerpruefung in 64-Byte-Stuecken */
    uint8_t page[64];
    for (uint32_t off = 0; off < SECTOR; off += sizeof(page)) {
        if (!flash_read(a + off, page, sizeof(page))) {
            return ST_SPI;
        }
        for (unsigned int i = 0; i < sizeof(page); ++i) {
            if (page[i] != 0xff) {
                return ST_ERASE_VERIFY;
            }
        }
    }
    return ST_OK;
}

static uint8_t cmd_program(uint32_t a, uint32_t len)
{
    if (len == 0 || len > BUF_SIZE || a >= FLASH_LIMIT || len > FLASH_LIMIT - a) {
        return ST_BAD_ARG;
    }
    uint32_t done = 0;
    while (done < len) {
        uint32_t chunk = PAGE - ((a + done) & (PAGE - 1));
        if (chunk > len - done) {
            chunk = len - done;
        }
        bool skip = true;   /* reine 0xFF-Seiten muessen nicht programmiert werden */
        for (uint32_t i = 0; i < chunk; ++i) {
            if (BUF[done + i] != 0xff) {
                skip = false;
                break;
            }
        }
        if (!skip) {
            if (!write_enable()) {
                return ST_SPI;
            }
            bool ok = spi_begin(0x02) && spi_addr(a + done);
            for (uint32_t i = 0; ok && i < chunk; ++i) {
                ok = spi_tx(BUF[done + i]);
            }
            spi_end();
            if (!ok) {
                return ST_SPI;
            }
            if (!wait_done(50000)) {
                return ST_TIMEOUT;
            }
        }
        done += chunk;
    }
    /* Zuruecklesen und vergleichen */
    uint8_t tmp[64];
    for (uint32_t off = 0; off < len; off += sizeof(tmp)) {
        uint32_t n = len - off < sizeof(tmp) ? len - off : sizeof(tmp);
        if (!flash_read(a + off, tmp, n)) {
            return ST_SPI;
        }
        for (uint32_t i = 0; i < n; ++i) {
            if (tmp[i] != BUF[off + i]) {
                put32(M_RESULT, a + off + i);
                return ST_PROGRAM_VERIFY;
            }
        }
    }
    return ST_OK;
}

static uint8_t cmd_flashcrc(uint32_t a, uint32_t len)
{
    if (a >= FLASH_LIMIT || len > FLASH_LIMIT - a) {
        return ST_BAD_ARG;
    }
    uint32_t crc = 0xffffffffu;
    uint8_t tmp[64];
    for (uint32_t off = 0; off < len; off += sizeof(tmp)) {
        uint32_t n = len - off < sizeof(tmp) ? len - off : sizeof(tmp);
        if (!flash_read(a + off, tmp, n)) {
            return ST_SPI;
        }
        for (uint32_t i = 0; i < n; ++i) {
            crc = crc32_update(crc, tmp[i]);
        }
    }
    put32(M_RESULT, ~crc);
    return ST_OK;
}

static uint8_t cmd_bufcrc(uint32_t len)
{
    if (len > BUF_SIZE) {
        return ST_BAD_ARG;
    }
    uint32_t total = 0xffffffffu;
    for (uint32_t blk = 0; blk < BUF_SIZE / PAGE; ++blk) {
        uint32_t crc = 0xffffffffu;
        for (uint32_t i = blk * PAGE; i < (blk + 1) * PAGE && i < len; ++i) {
            crc = crc32_update(crc, BUF[i]);
            total = crc32_update(total, BUF[i]);
        }
        put32(M_BLKCRC + 4 * blk, ~crc);
    }
    put32(M_RESULT, ~total);
    return ST_OK;
}

static uint8_t cmd_id(void)
{
    uint8_t id[3] = {0, 0, 0};
    uint8_t st = 0xff;
    bool ok = spi_begin(0x9f) && spi_rx(id, 3);
    spi_end();
    ok = ok && flash_status(&st);
    MB[M_JEDEC] = id[0];
    MB[M_JEDEC + 1] = id[1];
    MB[M_JEDEC + 2] = id[2];
    MB[M_JEDEC + 3] = st;
    if (!ok) {
        return ST_SPI;
    }
    return (id[0] == 0x00 || id[0] == 0xff) ? ST_NO_FLASH : ST_OK;
}

static uint8_t execute(uint8_t cmd, uint32_t a, uint32_t len)
{
    switch (cmd) {
    case CMD_ID: return cmd_id();
    case CMD_BUFCRC: return cmd_bufcrc(len);
    case CMD_ERASE: return cmd_erase(a);
    case CMD_PROGRAM: return cmd_program(a, len);
    case CMD_FLASHCRC: return cmd_flashcrc(a, len);
    case CMD_READ:
        if (len > BUF_SIZE || a >= FLASH_LIMIT || len > FLASH_LIMIT - a) {
            return ST_BAD_ARG;
        }
        return flash_read(a, BUF, len) ? ST_OK : ST_SPI;
    default: return ST_UNKNOWN_CMD;
    }
}

int main(void)
{
    reg_irq_en = 0;
    WATCHDOG_DISABLE;
    for (unsigned int i = 0; i < M_END; ++i) {
        MB[i] = 0;
    }
    pin_output(LED_RED, true);
    pin_output(LED_GREEN, false);     /* gruen: bereit */

    /* Flash aus einem evtl. Deep-Power-Down holen */
    spi_begin(0xab);
    spi_end();
    delay_cycles(10000);

    MB[M_MAGIC] = 'H';
    MB[M_MAGIC + 1] = 'S';
    MB[M_MAGIC + 2] = 'F';
    MB[M_MAGIC + 3] = 'L';

    uint8_t seq = 0;
    for (;;) {
        uint8_t cmd = MB[M_CMD];
        if (!cmd) {
            continue;
        }
        MB[M_STATUS] = ST_BUSY;
        pin_output(LED_RED, false);
        uint32_t a = get32(M_ADDR);
        uint32_t len = get32(M_LEN);
        uint32_t crc = 0xffffffffu;
        crc = crc32_update(crc, cmd);
        for (int i = 0; i < 4; ++i) {
            crc = crc32_update(crc, a >> (8 * i));
        }
        for (int i = 0; i < 4; ++i) {
            crc = crc32_update(crc, len >> (8 * i));
        }
        uint8_t st = (~crc == get32(M_PCRC)) ? execute(cmd, a, len) : ST_BAD_PARAM_CRC;
        pin_output(LED_RED, true);
        MB[M_STATUS] = st;
        MB[M_CMD] = 0;
        MB[M_SEQ] = ++seq;
    }
}
