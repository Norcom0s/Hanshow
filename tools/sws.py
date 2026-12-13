"""Minimal Telink SWS master over a USB-UART (TX -1k- SWS - RX).

Max' erprobter SWS-Reader (Stand 2026-12-13). Kalibriert fuer FT232R:
Reset/Halt bei 230400 Baud, danach 0xB2 = 0x60 und 1 Mbaud fuer Lesen/Schreiben.
Die SPI-Hilfsfunktion erlaubt nur lesende Flash-Befehle (0x9F, 0x03, 0x05, 0x0B)."""
import time

import serial

FORBIDDEN_SPI = {0x01, 0x02, 0x06, 0x20, 0x52, 0xD8, 0xC7, 0x60, 0xB9}


def enc_byte(val, flag):
    # 10 SWS cells -> 5 UART bytes (2 cells each, 5 bit-times per cell).
    # '1' = 4 low + 1 high, '0' = 1 low + 4 high. Cells: flag, b7..b0, end('0').
    cells = [flag] + [(val >> (7 - i)) & 1 for i in range(8)] + [0]
    out = bytearray()
    for i in range(0, 10, 2):
        bits = []
        for c in cells[i:i + 2]:
            bits += [0, 0, 0, 0, 1] if c else [0, 1, 1, 1, 1]
        # bits[0] is the UART start bit (always 0), bits[9] the stop bit (always 1)
        assert bits[0] == 0 and bits[9] == 1
        b = 0
        for k, v in enumerate(bits[1:9]):
            b |= v << k
        out.append(b)
    return bytes(out)


class SWS:
    def __init__(self, port="COM8", baud=230400, alen=3):
        self.s = serial.Serial(port, baud, timeout=0.05)
        self.s.rts = False
        self.s.dtr = False
        self.alen = alen

    @classmethod
    def attach(cls, port="COM8", baud=1000000, alen=3):
        """Port oeffnen, ohne RTS/DTR zu aktivieren (kein NRST-Puls, kein Reset)."""
        s = serial.Serial()
        s.port = port
        s.baudrate = baud
        s.timeout = 0.05
        s.rts = False
        s.dtr = False
        s.open()
        d = cls.__new__(cls)
        d.s = s
        d.alen = alen
        return d

    def header(self, addr, rw):
        h = enc_byte(0x5A, 1)
        for sh in ([16, 8, 0] if self.alen == 3 else [8, 0]):
            h += enc_byte((addr >> sh) & 0xFF, 0)
        return h + enc_byte(rw, 0)

    def end(self):
        return enc_byte(0xFF, 1)

    def xfer(self, data, wait=0.01):
        self.s.reset_input_buffer()
        self.s.write(data)
        self.s.flush()
        time.sleep(wait)
        return self.s.read(65536)

    def write(self, addr, data):
        return self.xfer(self.header(addr, 0x00) + b"".join(enc_byte(d, 0) for d in data) + self.end())

    def activate(self, ms=600):
        """Reset ueber RTS (-> NRST) und CPU direkt nach dem Booten anhalten (0x602 = 0x05)."""
        blk = self.header(0x0602, 0x00) + enc_byte(0x05, 0) + self.end()
        self.s.write(self.end() + blk)
        self.s.dtr = True
        self.s.rts = True  # RTS low -> NRST low
        time.sleep(0.05)
        for _ in range(5):
            self.s.write(blk)
        self.s.rts = False
        t = time.time()
        while time.time() - t < ms / 1000:
            self.s.write(blk)
        self.s.dtr = False
        self.s.flush()
        time.sleep(0.02)
        self.s.reset_input_buffer()

    def set_speed(self, b2=0x60, baud=1000000, repeat=5):
        """0xB2 bei der aktuellen Baudrate setzen und danach auf die kalibrierte Baudrate wechseln."""
        for _ in range(repeat):
            self.write(0x00B2, [b2])
        self.s.baudrate = baud
        time.sleep(0.02)
        self.s.reset_input_buffer()

    def read_raw(self, addr, n, trig=b"\xff"):
        """Returns list of raw RX byte strings captured after each per-byte trigger."""
        self.xfer(self.header(addr, 0x80))
        res = []
        for _ in range(n):
            res.append(self.xfer(trig, wait=0.005))
        self.xfer(self.end())
        return res

    # ---- decoded reads (calibrated: UART 1 Mbaud, reg 0xb2 = 0x60) ----
    @staticmethod
    def _bit(b, first):
        if first:  # trigger echo merged with first cell: skip leading high bits
            k = 0
            while k < 8 and not (b >> k) & 1:
                k += 1
            while k < 8 and (b >> k) & 1:
                k += 1
            run = 0
            while k < 8 and not (b >> k) & 1:
                run += 1
                k += 1
            return 1 if run >= 6 else 0
        run = 0
        while run < 8 and not (b >> run) & 1:
            run += 1
        return 1 if run >= 6 else 0

    def _decode(self, rx, n):
        if len(rx) != 9 * n:
            raise IOError(f"rx len {len(rx)} != {9 * n}")
        out = bytearray()
        for i in range(n):
            g = rx[9 * i:9 * i + 9]
            v = 0
            for j in range(8):
                v = (v << 1) | self._bit(g[j], j == 0)
            out.append(v)
        return bytes(out)

    def read(self, addr, n, gap=0.0012):
        self.xfer(self.header(addr, 0x80))
        self.s.reset_input_buffer()
        t = time.perf_counter()
        for _ in range(n):
            while time.perf_counter() - t < gap:
                pass
            t = time.perf_counter()
            self.s.write(b"\xff")
        self.s.flush()
        time.sleep(0.03)
        rx = b""
        while True:
            chunk = self.s.read(65536)
            if not chunk:
                break
            rx += chunk
        self.xfer(self.end())
        return self._decode(rx, n)

    def read_retry(self, addr, n, tries=5):
        err = None
        for _ in range(tries):
            try:
                return self.read(addr, n)
            except IOError as e:
                err = e
        raise err

    # ---- flash via SPI master regs 0x0c (data) / 0x0d (ctrl), nur lesend ----
    def spi_cmd_read(self, cmd, n):
        if cmd[0] in FORBIDDEN_SPI or cmd[0] not in (0x9F, 0x03, 0x05, 0x0B):
            raise ValueError("only read-only SPI commands allowed")
        self.write(0x000D, [0x01])  # CS high
        self.write(0x000D, [0x00])  # CS low
        for c in cmd:
            self.write(0x000C, [c])
        self.write(0x000C, [0x00])  # launch first read
        self.write(0x000D, [0x0A])  # RD|SDO auto read, CS low
        self.write(0x00B3, [0x80])  # fifo mode
        try:
            data = self.read(0x000C, n)
        finally:
            self.write(0x00B3, [0x00])
            self.write(0x000D, [0x01])  # CS high
        return data

    def reset_run(self):
        self.s.rts = True
        time.sleep(0.05)
        self.s.rts = False

    def close(self):
        self.s.rts = False
        self.s.dtr = False
        self.s.close()
