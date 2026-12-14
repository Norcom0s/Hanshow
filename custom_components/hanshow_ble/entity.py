"""Gemeinsame Basis fuer die Entitaeten eines Schilds."""
from __future__ import annotations

from homeassistant.core import callback
from homeassistant.helpers import device_registry as dr
from homeassistant.helpers.device_registry import DeviceInfo
from homeassistant.helpers.dispatcher import async_dispatcher_connect
from homeassistant.helpers.entity import Entity

from .const import DOMAIN


class HanshowEntity(Entity):
    _attr_has_entity_name = True
    _attr_should_poll = False

    def __init__(self, tag, key: str) -> None:
        self.tag = tag
        self._attr_unique_id = f"{tag.address}_{key}"
        self._attr_translation_key = key
        self._attr_device_info = DeviceInfo(
            connections={(dr.CONNECTION_BLUETOOTH, tag.address)},
            identifiers={(DOMAIN, tag.address)},
            name=tag.name,
            manufacturer="Hanshow",
            model="Nebular 350R-N (eigene Firmware)",
        )

    async def async_added_to_hass(self) -> None:
        self.async_on_remove(
            async_dispatcher_connect(self.hass, self.tag.signal, self._handle_update)
        )

    @callback
    def _handle_update(self) -> None:
        self.async_write_ha_state()
