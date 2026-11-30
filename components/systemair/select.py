import esphome.codegen as cg
from esphome.components import select
import esphome.config_validation as cv
from esphome.const import CONF_ID, CONF_OPTIONS

from . import CONF_SYSTEMAIR_ID, SYSTEMAIR_CLIENT_SCHEMA, systemair_ns
from .helpers import entity_key, schema_args
from .registers import SELECTS

DEPENDENCIES = ["systemair"]

SystemairSelect = systemair_ns.class_("SystemairSelect", select.Select)

# user_mode shows the active mode (register 1160) but is changed through the mode change request register (1161),
# which takes the mode + 1.
WRITE_REDIRECTS = {"user_mode": (1161, 1)}


def _labels(reg):
    """Optional `options:` relabels the options, in the default order (e.g. in your language)."""

    def validate(value):
        value = cv.ensure_list(cv.string_strict)(value)
        if len(value) != len(reg.options):
            raise cv.Invalid(f"Needs {len(reg.options)} labels, for {', '.join(reg.options)}")
        return value

    return validate


CONFIG_SCHEMA = SYSTEMAIR_CLIENT_SCHEMA.extend(
    {
        cv.Optional(key): entity_key(
            reg,
            select.select_schema(SystemairSelect, **schema_args(reg, "icon", "entity_category")).extend(
                {cv.Optional(CONF_OPTIONS): _labels(reg)}
            ),
        )
        for key, reg in SELECTS.items()
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_SYSTEMAIR_ID])
    for key, reg in SELECTS.items():
        if key in config:
            conf = config[key]
            write_address, write_offset = WRITE_REDIRECTS.get(key, (reg.address, 0))
            var = cg.new_Pvariable(
                conf[CONF_ID], hub, reg.address, list(reg.options.values()), write_address, write_offset
            )
            await select.register_select(var, conf, options=conf.get(CONF_OPTIONS, list(reg.options.keys())))
            cg.add(hub.add_item(var))
            if key == "user_mode":
                cg.add(hub.track_auto_conditions())
