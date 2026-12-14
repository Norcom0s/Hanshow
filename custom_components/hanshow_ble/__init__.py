"""Hanshow-ESL mit eigener BLE-Firmware (hsble) in Home Assistant.

Das Schild wirbt alle 2 s mit Batteriespannung und der ID des angezeigten
Bildes. Home Assistant liest das passiv mit (auch ueber ESPHome-Bluetooth-
Proxys) und verbindet sich nur, wenn ein neues Bild geschickt werden soll.
"""
from __future__ import annotations

import asyncio
import io
import logging
from datetime import datetime
from typing import Any

import voluptuous as vol
from bleak_retry_connector import BleakClientWithServiceCache, establish_connection

from homeassistant.components import bluetooth
from homeassistant.config_entries import ConfigEntry
from homeassistant.const import CONF_ADDRESS, Platform
from homeassistant.core import HomeAssistant, ServiceCall, ServiceResponse, SupportsResponse, callback
from homeassistant.exceptions import HomeAssistantError, ServiceValidationError
from homeassistant.helpers import config_validation as cv, device_registry as dr
from homeassistant.helpers.aiohttp_client import async_get_clientsession
from homeassistant.helpers.dispatcher import async_dispatcher_send
from homeassistant.util import dt as dt_util

from .const import CMD_REBOOT, CMD_REDRAW, DOMAIN, SIGNAL_UPDATE, STATUS_TEXT
from .protocol import AdvState, TagError, Uploader, image_crc, parse_adv
from .render import planes_to_image, render, to_planes

_LOGGER = logging.getLogger(__name__)

PLATFORMS = [Platform.SENSOR, Platform.IMAGE]

ATTR_DEVICE_ID = "device_id"

DRAW_SCHEMA = vol.Schema(
    {
        vol.Required(ATTR_DEVICE_ID): vol.All(cv.ensure_list, [cv.string]),
        vol.Required("payload"): vol.All(cv.ensure_list, [dict]),
        vol.Optional("background", default="white"): cv.string,
        vol.Optional("rotate", default=0): vol.All(vol.Coerce(int), vol.In([0, 90, 180, 270])),
        vol.Optional("dither", default=False): cv.boolean,
        vol.Optional("force", default=False): cv.boolean,
        vol.Optional("dry_run", default=False): cv.boolean,
    }
)
SIMPLE_SCHEMA = vol.Schema({vol.Required(ATTR_DEVICE_ID): vol.All(cv.ensure_list, [cv.string])})


class HanshowTag:
    """Zustand eines Schilds und Verbindungsaufbau fuer Befehle."""

    def __init__(self, hass: HomeAssistant, entry: ConfigEntry) -> None:
        self.hass = hass
        self.entry = entry
        self.address: str = entry.data[CONF_ADDRESS]
        self.name: str = entry.title
        self.state: AdvState | None = None
        self.rssi: int | None = None
        self.last_seen: datetime | None = None
        self.last_upload: datetime | None = None
        self.last_error: str | None = None
        self.preview_png: bytes | None = None
        self.preview_time: datetime | None = None
        self._lock = asyncio.Lock()

    @property
    def signal(self) -> str:
        return SIGNAL_UPDATE.format(self.address)

    @callback
    def handle_adv(self, info: bluetooth.BluetoothServiceInfoBleak) -> None:
        st = parse_adv(info.manufacturer_data)
        if st is None:
            return
        self.state = st
        self.rssi = info.rssi
        self.last_seen = dt_util.utcnow()
        async_dispatcher_send(self.hass, self.signal)

    async def _connect(self):
        dev = bluetooth.async_ble_device_from_address(self.hass, self.address, connectable=True)
        if dev is None:
            raise HomeAssistantError(
                f"{self.name} ist nicht in Reichweite eines verbindungsfaehigen Bluetooth-Adapters/Proxys"
            )
        return await establish_connection(
            BleakClientWithServiceCache, dev, self.name, max_attempts=4
        )

    async def send_image(self, data: bytes, force: bool = False) -> bool:
        """Schickt ein Bild im Rohformat. False, wenn es schon angezeigt wird."""
        image_id = image_crc(data)
        if not force and self.state and self.state.image_id == image_id:
            _LOGGER.debug("%s zeigt Bild %08x bereits", self.name, image_id)
            return False
        async with self._lock:
            client = await self._connect()
            try:
                await Uploader(client).upload(data, image_id)
            except TagError as err:
                self.last_error = str(err)
                raise HomeAssistantError(f"{self.name}: {err}") from err
            finally:
                await client.disconnect()
        self.last_upload = dt_util.utcnow()
        self.last_error = None
        async_dispatcher_send(self.hass, self.signal)
        return True

    async def command(self, cmd: int) -> None:
        async with self._lock:
            client = await self._connect()
            try:
                rep = await Uploader(client).command(cmd)
            finally:
                await client.disconnect()
        if rep is not None and rep[1] != 0:
            raise HomeAssistantError(f"{self.name}: {STATUS_TEXT.get(rep[1], rep[1])}")

    def set_preview(self, data: bytes) -> None:
        buf = io.BytesIO()
        planes_to_image(data).save(buf, format="PNG")
        self.preview_png = buf.getvalue()
        self.preview_time = dt_util.utcnow()


async def async_setup_entry(hass: HomeAssistant, entry: ConfigEntry) -> bool:
    tag = HanshowTag(hass, entry)
    entry.runtime_data = tag

    entry.async_on_unload(
        bluetooth.async_register_callback(
            hass,
            lambda info, change: tag.handle_adv(info),
            bluetooth.BluetoothCallbackMatcher(address=tag.address, connectable=False),
            bluetooth.BluetoothScanningMode.PASSIVE,
        )
    )
    last = bluetooth.async_last_service_info(hass, tag.address, connectable=False)
    if last:
        tag.handle_adv(last)

    await hass.config_entries.async_forward_entry_setups(entry, PLATFORMS)
    _register_services(hass)
    return True


async def async_unload_entry(hass: HomeAssistant, entry: ConfigEntry) -> bool:
    return await hass.config_entries.async_unload_platforms(entry, PLATFORMS)


def _tags_for(hass: HomeAssistant, device_ids: list[str]) -> list[HanshowTag]:
    reg = dr.async_get(hass)
    tags = []
    for dev_id in device_ids:
        device = reg.async_get(dev_id)
        entry = None
        if device:
            for entry_id in device.config_entries:
                e = hass.config_entries.async_get_entry(entry_id)
                if e and e.domain == DOMAIN and getattr(e, "runtime_data", None):
                    entry = e
        if entry is None:
            raise ServiceValidationError(f"Kein Hanshow-Schild mit Geraete-ID {dev_id}")
        tags.append(entry.runtime_data)
    return tags


async def _fetch_images(hass: HomeAssistant, payload: list[dict]) -> None:
    """Laedt Bilder fuer image-Elemente vorab (URL oder erlaubter lokaler Pfad)."""
    session = async_get_clientsession(hass)
    for el in payload:
        if el.get("type") != "image":
            continue
        if "url" in el:
            async with session.get(el["url"]) as resp:
                resp.raise_for_status()
                el["_data"] = await resp.read()
        elif "path" in el:
            path = el["path"]
            if not hass.config.is_allowed_path(path):
                raise ServiceValidationError(f"Pfad nicht freigegeben (allowlist_external_dirs): {path}")
            el["_data"] = await hass.async_add_executor_job(_read_file, path)
        else:
            raise ServiceValidationError("image-Element braucht url oder path")


def _read_file(path: str) -> bytes:
    with open(path, "rb") as f:
        return f.read()


def _register_services(hass: HomeAssistant) -> None:
    if hass.services.has_service(DOMAIN, "drawcustom"):
        return

    async def drawcustom(call: ServiceCall) -> ServiceResponse:
        payload = [dict(el) for el in call.data["payload"]]
        await _fetch_images(hass, payload)
        rotate = call.data["rotate"]

        def build() -> bytes:
            img = render(payload, call.data["background"], rotate, image_loader=lambda el: el["_data"])
            return to_planes(img, rotate, call.data["dither"])

        try:
            data = await hass.async_add_executor_job(build)
        except (ValueError, KeyError, OSError) as err:
            raise ServiceValidationError(f"Zeichenliste fehlerhaft: {err}") from err

        results = {}
        for tag in _tags_for(hass, call.data[ATTR_DEVICE_ID]):
            await hass.async_add_executor_job(tag.set_preview, data)
            async_dispatcher_send(hass, tag.signal)
            if call.data["dry_run"]:
                results[tag.name] = "nur Vorschau"
                continue
            sent = await tag.send_image(data, call.data["force"])
            results[tag.name] = "gesendet" if sent else "unveraendert"
        return {"results": results} if call.return_response else None

    async def simple(call: ServiceCall, cmd: int) -> None:
        for tag in _tags_for(hass, call.data[ATTR_DEVICE_ID]):
            await tag.command(cmd)

    async def redraw(call: ServiceCall) -> None:
        await simple(call, CMD_REDRAW)

    async def reboot(call: ServiceCall) -> None:
        await simple(call, CMD_REBOOT)

    hass.services.async_register(
        DOMAIN, "drawcustom", drawcustom, schema=DRAW_SCHEMA, supports_response=SupportsResponse.OPTIONAL
    )
    hass.services.async_register(DOMAIN, "redraw", redraw, schema=SIMPLE_SCHEMA)
    hass.services.async_register(DOMAIN, "reboot", reboot, schema=SIMPLE_SCHEMA)
