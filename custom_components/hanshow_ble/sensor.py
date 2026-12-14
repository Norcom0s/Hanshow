"""Sensoren aus der Bluetooth-Werbung des Schilds."""
from __future__ import annotations

from homeassistant.components.sensor import (
    SensorDeviceClass,
    SensorEntity,
    SensorStateClass,
)
from homeassistant.const import (
    PERCENTAGE,
    SIGNAL_STRENGTH_DECIBELS_MILLIWATT,
    EntityCategory,
    UnitOfElectricPotential,
)

from .const import FLAG_BUSY, FLAG_LOW_BATTERY, FLAG_REFRESH_FAIL, FLAG_VALID
from .entity import HanshowEntity

# Zwei 3-V-Knopfzellen parallel: ab 3,0 V voll, unter 2,2 V schaltet die Firmware Refreshs ab
VBAT_FULL = 3000
VBAT_EMPTY = 2200


async def async_setup_entry(hass, entry, async_add_entities):
    tag = entry.runtime_data
    async_add_entities(
        [
            VoltageSensor(tag),
            BatterySensor(tag),
            StatusSensor(tag),
            ImageIdSensor(tag),
            LastUpdateSensor(tag),
            RssiSensor(tag),
        ]
    )


class _Base(HanshowEntity, SensorEntity):
    key = ""

    def __init__(self, tag) -> None:
        super().__init__(tag, self.key)

    @property
    def available(self) -> bool:
        return self.tag.state is not None


class VoltageSensor(_Base):
    key = "voltage"
    _attr_device_class = SensorDeviceClass.VOLTAGE
    _attr_state_class = SensorStateClass.MEASUREMENT
    _attr_native_unit_of_measurement = UnitOfElectricPotential.VOLT
    _attr_suggested_display_precision = 2
    _attr_entity_category = EntityCategory.DIAGNOSTIC

    @property
    def native_value(self):
        return self.tag.state.vbat_mv / 1000 if self.tag.state else None


class BatterySensor(_Base):
    key = "battery"
    _attr_device_class = SensorDeviceClass.BATTERY
    _attr_state_class = SensorStateClass.MEASUREMENT
    _attr_native_unit_of_measurement = PERCENTAGE

    @property
    def native_value(self):
        if not self.tag.state:
            return None
        mv = self.tag.state.vbat_mv
        return max(0, min(100, round((mv - VBAT_EMPTY) * 100 / (VBAT_FULL - VBAT_EMPTY))))


class StatusSensor(_Base):
    key = "status"
    _attr_device_class = SensorDeviceClass.ENUM
    _attr_options = ["bereit", "zeichnet", "kein_bild", "fehler", "batterie_schwach"]

    @property
    def native_value(self):
        st = self.tag.state
        if not st:
            return None
        if st.flags & FLAG_BUSY:
            return "zeichnet"
        if st.flags & FLAG_REFRESH_FAIL:
            return "fehler"
        if st.flags & FLAG_LOW_BATTERY:
            return "batterie_schwach"
        if not st.flags & FLAG_VALID:
            return "kein_bild"
        return "bereit"

    @property
    def extra_state_attributes(self):
        return {"letzter_fehler": self.tag.last_error}


class ImageIdSensor(_Base):
    key = "image_id"
    _attr_entity_category = EntityCategory.DIAGNOSTIC

    @property
    def native_value(self):
        return f"{self.tag.state.image_id:08x}" if self.tag.state else None


class LastUpdateSensor(_Base):
    key = "last_update"
    _attr_device_class = SensorDeviceClass.TIMESTAMP

    @property
    def available(self) -> bool:
        return True

    @property
    def native_value(self):
        return self.tag.last_upload


class RssiSensor(_Base):
    key = "rssi"
    _attr_device_class = SensorDeviceClass.SIGNAL_STRENGTH
    _attr_state_class = SensorStateClass.MEASUREMENT
    _attr_native_unit_of_measurement = SIGNAL_STRENGTH_DECIBELS_MILLIWATT
    _attr_entity_category = EntityCategory.DIAGNOSTIC
    _attr_entity_registry_enabled_default = False

    @property
    def native_value(self):
        return self.tag.rssi
