import esphome.config_validation as cv
from esphome.const import (
    CONF_ACCURACY_DECIMALS,
    CONF_DEVICE_CLASS,
    CONF_ENTITY_CATEGORY,
    CONF_ICON,
    CONF_NAME,
    CONF_STATE_CLASS,
    CONF_UNIT_OF_MEASUREMENT,
)

from .registers import Reg

_SCHEMA_ARGS = {
    CONF_UNIT_OF_MEASUREMENT: "unit",
    CONF_ACCURACY_DECIMALS: "accuracy",
    CONF_DEVICE_CLASS: "device_class",
    CONF_STATE_CLASS: "state_class",
    CONF_ICON: "icon",
    CONF_ENTITY_CATEGORY: "category",
}


def schema_args(reg: Reg, *allowed: str) -> dict:
    """Arguments for <platform>_schema() from a register row, limited to the ones that platform takes."""
    args = {}
    for arg, attr in _SCHEMA_ARGS.items():
        value = getattr(reg, attr)
        if arg in allowed and value is not None:
            args[arg] = value
    return args


def entity_key(reg: Reg, schema):
    """Config key for one register: `key:` alone gives the default name; `name:` and the usual entity options
    override it."""

    def defaults(value):
        value = {} if value is None else dict(cv.Schema({}, extra=cv.ALLOW_EXTRA)(value))
        value.setdefault(CONF_NAME, reg.name)
        return value

    return cv.All(defaults, schema)
