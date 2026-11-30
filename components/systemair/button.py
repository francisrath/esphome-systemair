import esphome.codegen as cg
from esphome.components import button
import esphome.config_validation as cv
from esphome.const import CONF_ID, ENTITY_CATEGORY_CONFIG

from . import CONF_SYSTEMAIR_ID, SYSTEMAIR_CLIENT_SCHEMA, systemair_ns
from .helpers import entity_key
from .registers import Reg

DEPENDENCIES = ["systemair"]

CONF_FILTER_RESET = "filter_reset"

SystemairFilterResetButton = systemair_ns.class_("SystemairFilterResetButton", button.Button)

CONFIG_SCHEMA = SYSTEMAIR_CLIENT_SCHEMA.extend(
    {
        cv.Optional(CONF_FILTER_RESET): entity_key(
            Reg(7000, "Filter changed"),
            button.button_schema(
                SystemairFilterResetButton, icon="mdi:air-filter", entity_category=ENTITY_CATEGORY_CONFIG
            ),
        ),
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_SYSTEMAIR_ID])
    if conf := config.get(CONF_FILTER_RESET):
        var = cg.new_Pvariable(conf[CONF_ID], hub)
        await button.register_button(var, conf)
        cg.add(hub.add_item(var))
