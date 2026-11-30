import esphome.codegen as cg
from esphome.components import switch
import esphome.config_validation as cv
from esphome.const import CONF_ID

from . import CONF_SYSTEMAIR_ID, SYSTEMAIR_CLIENT_SCHEMA, systemair_ns
from .helpers import entity_key, schema_args
from .registers import SWITCHES

DEPENDENCIES = ["systemair"]

SystemairSwitch = systemair_ns.class_("SystemairSwitch", switch.Switch)

CONFIG_SCHEMA = SYSTEMAIR_CLIENT_SCHEMA.extend(
    {
        cv.Optional(key): entity_key(
            reg, switch.switch_schema(SystemairSwitch, **schema_args(reg, "icon", "entity_category"))
        )
        for key, reg in SWITCHES.items()
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_SYSTEMAIR_ID])
    for key, reg in SWITCHES.items():
        if key in config:
            conf = config[key]
            var = cg.new_Pvariable(conf[CONF_ID], hub, reg.address)
            await switch.register_switch(var, conf)
            cg.add(hub.add_item(var))
