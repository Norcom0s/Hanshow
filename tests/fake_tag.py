"""Simuliertes Schild: spricht das Steuerprotokoll der Firmware hsble nach."""
import struct
import zlib

from custom_components.hanshow_ble.const import UUID_CTRL


class FakeTag:
    def __init__(self, mtu=247, notify_begin=True):
        self.mtu_size = mtu
        self.notify_cb = None
        self.buf = bytearray()
        self.expect = 0
        self.length = 0
        self.image_id = None
        self.stored = None
        self.disconnected = False
        self.notify_begin = notify_begin
        self.writes = 0

    async def start_notify(self, uuid, cb):
        assert uuid == UUID_CTRL
        self.notify_cb = cb

    def _reply(self, data):
        self.notify_cb(None, bytearray(data))

    async def write_gatt_char(self, uuid, data, response=True):
        assert uuid == UUID_CTRL
        self.writes += 1
        data = bytes(data)
        cmd = data[0]
        if cmd == 1:
            self.image_id, self.length, fmt = struct.unpack_from("<IIB", data, 1)
            assert fmt == 0 and self.length == 17664
            self.buf = bytearray(self.length)
            self.expect = 0
            if self.notify_begin:
                self._reply(bytes([1, 0]) + struct.pack("<H", self.mtu_size))
        elif cmd == 2:
            off = struct.unpack_from("<I", data, 1)[0]
            assert len(data) <= self.mtu_size - 3
            if off != self.expect:
                self._reply(bytes([2, 2]) + struct.pack("<I", self.expect))
                return
            part = data[5:]
            self.buf[off:off + len(part)] = part
            self.expect += len(part)
        elif cmd == 3:
            crc = struct.unpack_from("<I", data, 1)[0]
            ok = self.expect == self.length and zlib.crc32(self.buf) == crc
            if ok:
                self.stored = bytes(self.buf)
            self._reply(bytes([3, 0 if ok else 3]))
        elif cmd in (4, 5):
            self._reply(bytes([cmd, 0]))

    async def disconnect(self):
        self.disconnected = True
