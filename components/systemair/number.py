import esphome.codegen as cg
from esphome.components import number
import esphome.config_validation as cv
from esphome.const import CONF_ID

from . import CONF_SYSTEMAIR_ID, SYSTEMAIR_CLIENT_SCHEMA, VALUE_TYPES, systemair_ns
from .helpers import entity_key, schema_args
from .registers import NUMBERS

DEPENDENCIES = ["systemair"]

SystemairNumber = systemair_ns.class_("SystemairNumber", number.Number)

CONFIG_SCHEMA = SYSTEMAIR_CLIENT_SCHEMA.extend(
    {
        cv.Optional(key): entity_key(
            reg,
            number.number_schema(
                SystemairNumber, **schema_args(reg, "unit_of_measurement", "device_class", "icon", "entity_category")
            ),
        )
        for key, reg in NUMBERS.items()
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_SYSTEMAIR_ID])
    for key, reg in NUMBERS.items():
        if key in config:
            conf = config[key]
            var = cg.new_Pvariable(conf[CONF_ID], hub, reg.address, VALUE_TYPES[reg.value_type], reg.scale)
            await number.register_number(var, conf, min_value=reg.min, max_value=reg.max, step=reg.step)
            cg.add(hub.add_item(var))
