import esphome.codegen as cg
from esphome.components import text_sensor
import esphome.config_validation as cv

from . import CONF_SYSTEMAIR_ID, SYSTEMAIR_CLIENT_SCHEMA
from .helpers import entity_key
from .registers import Reg

DEPENDENCIES = ["systemair"]

# Published by the hub: the unit model (registers 8020-8039, ASCII) and the result of the start-up check.
TEXT_SENSORS = {
    "model": (Reg(8020, "Model", icon="mdi:information-outline", category="diagnostic"), "set_model_text_sensor"),
    "modbus_status": (Reg(17000, "Modbus status", icon="mdi:lan-check", category="diagnostic"),
                      "set_status_text_sensor"),
}

CONFIG_SCHEMA = SYSTEMAIR_CLIENT_SCHEMA.extend(
    {
        cv.Optional(key): entity_key(
            reg, text_sensor.text_sensor_schema(icon=reg.icon, entity_category=reg.category)
        )
        for key, (reg, _) in TEXT_SENSORS.items()
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_SYSTEMAIR_ID])
    for key, (_, setter) in TEXT_SENSORS.items():
        if key in config:
            sens = await text_sensor.new_text_sensor(config[key])
            cg.add(getattr(hub, setter)(sens))
