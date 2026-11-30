import esphome.codegen as cg
from esphome.components import climate
import esphome.config_validation as cv

from . import CONF_SYSTEMAIR_ID, SYSTEMAIR_CLIENT_SCHEMA, systemair_ns
from .helpers import entity_key
from .registers import Reg

DEPENDENCIES = ["systemair"]

CONF_CURRENT_TEMPERATURE = "current_temperature"
# Which temperature the thermostat shows as current. Protocol addresses.
CURRENT_TEMPERATURE_REGISTERS = {"supply": 12102, "extract": 12543, "room": 12103, "outdoor": 12101}

SystemairClimate = systemair_ns.class_("SystemairClimate", climate.Climate, cg.Component)

CONFIG_SCHEMA = entity_key(
    Reg(2000, "Ventilation"),
    climate.climate_schema(SystemairClimate)
    .extend(SYSTEMAIR_CLIENT_SCHEMA)
    .extend(
        {
            cv.Optional(CONF_CURRENT_TEMPERATURE, default="supply"): cv.enum(
                CURRENT_TEMPERATURE_REGISTERS, lower=True
            ),
        }
    )
    .extend(cv.COMPONENT_SCHEMA),
)


async def to_code(config):
    var = await climate.new_climate(config)
    await cg.register_component(var, config)
    cg.add(var.set_hub(await cg.get_variable(config[CONF_SYSTEMAIR_ID])))
    cg.add(var.set_current_temperature_register(CURRENT_TEMPERATURE_REGISTERS[config[CONF_CURRENT_TEMPERATURE]]))
