import esphome.codegen as cg
from esphome.components import sensor
import esphome.config_validation as cv
from esphome.const import CONF_ID

from . import CONF_SYSTEMAIR_ID, SYSTEMAIR_CLIENT_SCHEMA, VALUE_TYPES, systemair_ns
from .helpers import entity_key, schema_args
from .registers import SENSORS

DEPENDENCIES = ["systemair"]

SystemairSensor = systemair_ns.class_("SystemairSensor", sensor.Sensor)

_ARGS = ("unit_of_measurement", "accuracy_decimals", "device_class", "state_class", "icon", "entity_category")

CONFIG_SCHEMA = SYSTEMAIR_CLIENT_SCHEMA.extend(
    {
        cv.Optional(key): entity_key(reg, sensor.sensor_schema(SystemairSensor, **schema_args(reg, *_ARGS)))
        for key, reg in SENSORS.items()
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_SYSTEMAIR_ID])
    for key, reg in SENSORS.items():
        if key in config:
            conf = config[key]
            var = cg.new_Pvariable(conf[CONF_ID], reg.address, VALUE_TYPES[reg.value_type], reg.scale)
            await sensor.register_sensor(var, conf)
            cg.add(hub.add_item(var))
