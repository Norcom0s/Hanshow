"""Bluetooth-Protokoll der eigenen Hanshow-Firmware (siehe firmware/hsble/PROTOCOL.md)."""
from __future__ import annotations

import asyncio
import logging
import struct
import zlib
from dataclasses import dataclass

from .const import (
    CMD_BEGIN,
    CMD_DATA,
    CMD_END,
    COMPANY_ID,
    STATUS_TEXT,
    UUID_CTRL,
)

_LOGGER = logging.getLogger(__name__)


@dataclass
class AdvState:
    """Inhalt der Herstellerdaten in der Werbung."""

    proto: int
    vbat_mv: int
    image_id: int
    flags: int


def parse_adv(manufacturer_data: dict[int, bytes]) -> AdvState | None:
    data = manufacturer_data.get(COMPANY_ID)
    if not data or len(data) < 8 or data[0] != 1:
        return None
    vbat, image_id, flags = struct.unpack_from("<HIB", data, 1)
    return AdvState(data[0], vbat, image_id, flags)


class TagError(Exception):
    """Fehlermeldung des Schilds."""


def image_crc(data: bytes) -> int:
    return zlib.crc32(data) & 0xFFFFFFFF


class Uploader:
    """Ueberträgt ein Bild ueber eine verbundene BleakClient-Instanz."""

    def __init__(self, client) -> None:
        self._client = client
        self._queue: asyncio.Queue[bytes] = asyncio.Queue()

    def _on_notify(self, _sender, data: bytearray) -> None:
        self._queue.put_nowait(bytes(data))

    async def _reply(self, cmd: int, timeout: float) -> bytes | None:
        try:
            while True:
                data = await asyncio.wait_for(self._queue.get(), timeout)
                if data and data[0] == cmd:
                    return data
        except asyncio.TimeoutError:
            return None

    async def _write(self, data: bytes, response: bool = True) -> None:
        await self._client.write_gatt_char(UUID_CTRL, data, response=response)

    async def command(self, cmd: int, payload: bytes = b"", timeout: float = 5.0) -> bytes | None:
        await self._client.start_notify(UUID_CTRL, self._on_notify)
        await self._write(bytes([cmd]) + payload)
        return await self._reply(cmd, timeout)

    async def upload(self, data: bytes, image_id: int) -> None:
        await self._client.start_notify(UUID_CTRL, self._on_notify)
        await self._write(struct.pack("<BIIB", CMD_BEGIN, image_id, len(data), 0))
        rep = await self._reply(CMD_BEGIN, 5.0)
        if rep is not None and rep[1] != 0:
            raise TagError(f"BEGIN: {STATUS_TEXT.get(rep[1], rep[1])}")
        client_mtu = getattr(self._client, "mtu_size", 23) or 23
        tag_mtu = rep[2] | (rep[3] << 8) if rep is not None and len(rep) >= 4 else 0
        # ESPHome-Proxys melden bei Verbindungen mit Dienst-Cache oft 23, obwohl
        # danach eine groessere MTU ausgehandelt wurde. Das Schild kennt die echte.
        mtu = tag_mtu if tag_mtu >= 23 else client_mtu
        _LOGGER.debug("MTU Client %d, Schild %d -> %d", client_mtu, tag_mtu, mtu)
        chunk = max(1, mtu - 3 - 5)
        off = 0
        while off < len(data):
            part = data[off:off + chunk]
            # Schreiben mit Antwort: ueber ESPHome-Proxys zuverlaessig
            try:
                await self._write(struct.pack("<BI", CMD_DATA, off) + part)
            except Exception as err:  # noqa: BLE001
                if chunk <= 15:
                    raise
                _LOGGER.debug("Schreiben mit %d Byte fehlgeschlagen (%s), nehme 15", chunk, err)
                chunk = 15
                continue
            off += len(part)
            while not self._queue.empty():
                rep = self._queue.get_nowait()
                if rep[0] == CMD_DATA and rep[1] == 2 and len(rep) >= 6:
                    off = struct.unpack_from("<I", rep, 2)[0]
                    _LOGGER.debug("Schild erwartet Offset %d", off)
        await self._write(struct.pack("<BI", CMD_END, image_crc(data)))
        rep = await self._reply(CMD_END, 10.0)
        if rep is None:
            raise TagError("keine Antwort auf END")
        if rep[1] != 0:
            raise TagError(f"END: {STATUS_TEXT.get(rep[1], rep[1])}")
