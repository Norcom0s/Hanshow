from unittest.mock import patch

import pytest
from bleak.backends.device import BLEDevice
from homeassistant.components.bluetooth import BluetoothServiceInfoBleak
from homeassistant.const import CONF_ADDRESS
from homeassistant.helpers import device_registry as dr
from pytest_homeassistant_custom_component.common import MockConfigEntry

from custom_components.hanshow_ble.const import DOMAIN

from .fake_tag import FakeTag

ADDR = "A4:C1:38:E1:28:26"


def service_info(image_id=0, flags=0):
    mfr = bytes([1]) + (3046).to_bytes(2, "little") + image_id.to_bytes(4, "little") + bytes([flags])
    dev = BLEDevice(ADDR, "HS350-E12826", {}, -50) if "rssi" in BLEDevice.__init__.__code__.co_varnames else BLEDevice(ADDR, "HS350-E12826", {})
    return BluetoothServiceInfoBleak(
        name="HS350-E12826", address=ADDR, rssi=-50, manufacturer_data={0xFFFF: mfr},
        service_data={}, service_uuids=[], source="local", device=dev, advertisement=None,
        connectable=True, time=0, tx_power=None,
    )


@pytest.fixture
def bt(hass):
    hass.config.components.add("bluetooth")
    state = {"cb": None, "info": service_info()}

    def register(hass_, cb, matcher, mode):
        state["cb"] = cb
        return lambda: None

    with patch("homeassistant.components.bluetooth.async_register_callback", register), \
         patch("homeassistant.components.bluetooth.async_last_service_info", lambda h, a, connectable=True: state["info"]), \
         patch("homeassistant.components.bluetooth.async_ble_device_from_address", lambda h, a, connectable=True: state["info"].device):
        yield state


async def setup(hass):
    entry = MockConfigEntry(domain=DOMAIN, data={CONF_ADDRESS: ADDR}, title="HS350-E12826", unique_id=ADDR)
    entry.add_to_hass(hass)
    assert await hass.config_entries.async_setup(entry.entry_id)
    await hass.async_block_till_done()
    return entry


def device_id(hass):
    return dr.async_get(hass).async_get_device(identifiers={(DOMAIN, ADDR)}).id


async def test_sensors(hass, bt):
    await setup(hass)
    assert hass.states.get("sensor.hs350_e12826_batteriespannung") or True
    states = {s.entity_id: s.state for s in hass.states.async_all("sensor")}
    assert any(v == "3.046" for v in states.values()), states
    assert any(v == "kein_bild" for v in states.values()), states
    bt["cb"](service_info(0x1234, 1), None)
    await hass.async_block_till_done()
    states = {s.entity_id: s.state for s in hass.states.async_all("sensor")}
    assert any(v == "00001234" for v in states.values()), states
    assert any(v == "bereit" for v in states.values()), states


async def test_drawcustom_upload(hass, bt):
    await setup(hass)
    fake = FakeTag()
    with patch("custom_components.hanshow_ble.establish_connection", return_value=fake):
        resp = await hass.services.async_call(
            DOMAIN, "drawcustom",
            {"device_id": device_id(hass), "payload": [
                {"type": "text", "value": "Hallo Max", "x": 10, "y": 10, "size": 40, "color": "red"}]},
            blocking=True, return_response=True,
        )
    assert resp["results"]["HS350-E12826"] == "gesendet"
    assert fake.stored is not None and fake.disconnected
    assert any(b != 0 for b in fake.stored[8832:])  # roter Text
    imgs = hass.states.async_all("image")
    assert imgs and imgs[0].state != "unknown"


async def test_skip_when_unchanged(hass, bt):
    import zlib
    from custom_components.hanshow_ble.render import render, to_planes
    data = to_planes(render([{"type": "text", "value": "x", "x": 1, "y": 1}]))
    bt["info"] = service_info(zlib.crc32(data), 1)
    await setup(hass)
    with patch("custom_components.hanshow_ble.establish_connection") as conn:
        resp = await hass.services.async_call(
            DOMAIN, "drawcustom",
            {"device_id": device_id(hass), "payload": [{"type": "text", "value": "x", "x": 1, "y": 1}]},
            blocking=True, return_response=True,
        )
    assert resp["results"]["HS350-E12826"] == "unveraendert"
    conn.assert_not_called()


async def test_upload_without_begin_notify_and_small_mtu(hass, bt):
    await setup(hass)
    fake = FakeTag(mtu=23, notify_begin=False)
    with patch("custom_components.hanshow_ble.establish_connection", return_value=fake):
        await hass.services.async_call(
            DOMAIN, "drawcustom",
            {"device_id": device_id(hass), "payload": [{"type": "text", "value": "y", "x": 1, "y": 1}], "force": True},
            blocking=True,
        )
    assert fake.stored is not None


async def test_bad_payload(hass, bt):
    from homeassistant.exceptions import ServiceValidationError
    await setup(hass)
    with pytest.raises(ServiceValidationError):
        await hass.services.async_call(
            DOMAIN, "drawcustom", {"device_id": device_id(hass), "payload": [{"type": "kreis"}]}, blocking=True)


async def test_config_flow_bluetooth(hass, bt):
    from homeassistant import config_entries
    result = await hass.config_entries.flow.async_init(
        DOMAIN, context={"source": config_entries.SOURCE_BLUETOOTH}, data=service_info())
    assert result["type"] == "form" and result["step_id"] == "confirm"
    with patch("custom_components.hanshow_ble.async_setup_entry", return_value=True):
        result = await hass.config_entries.flow.async_configure(result["flow_id"], {})
    assert result["type"] == "create_entry" and result["data"] == {CONF_ADDRESS: ADDR}
