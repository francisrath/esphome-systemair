import esphome.codegen as cg
from esphome.components import binary_sensor
import esphome.config_validation as cv
from esphome.const import CONF_ID

from . import CONF_SYSTEMAIR_ID, SYSTEMAIR_CLIENT_SCHEMA, systemair_ns
from .helpers import entity_key, schema_args
from .registers import BINARY_SENSORS

DEPENDENCIES = ["systemair"]

SystemairBinarySensor = systemair_ns.class_("SystemairBinarySensor", binary_sensor.BinarySensor)

CONFIG_SCHEMA = SYSTEMAIR_CLIENT_SCHEMA.extend(
    {
        cv.Optional(key): entity_key(
            reg,
            binary_sensor.binary_sensor_schema(
                SystemairBinarySensor, **schema_args(reg, "device_class", "icon", "entity_category")
            ),
        )
        for key, reg in BINARY_SENSORS.items()
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_SYSTEMAIR_ID])
    for key, reg in BINARY_SENSORS.items():
        if key in config:
            conf = config[key]
            var = cg.new_Pvariable(conf[CONF_ID], reg.address, reg.bitmask & 0xFFFF)
            await binary_sensor.register_binary_sensor(var, conf)
            cg.add(hub.add_item(var))
