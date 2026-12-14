"""Vorschau des zuletzt gezeichneten Bildes."""
from __future__ import annotations

from homeassistant.components.image import ImageEntity
from homeassistant.core import callback

from .entity import HanshowEntity


async def async_setup_entry(hass, entry, async_add_entities):
    async_add_entities([PreviewImage(hass, entry.runtime_data)])


class PreviewImage(HanshowEntity, ImageEntity):
    _attr_content_type = "image/png"

    def __init__(self, hass, tag) -> None:
        HanshowEntity.__init__(self, tag, "preview")
        ImageEntity.__init__(self, hass)

    @callback
    def _handle_update(self) -> None:
        if self.tag.preview_time != self._attr_image_last_updated:
            self._attr_image_last_updated = self.tag.preview_time
        self.async_write_ha_state()

    async def async_image(self) -> bytes | None:
        return self.tag.preview_png
