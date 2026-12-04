import esphome.codegen as cg
from esphome.components import sensor
import esphome.config_validation as cv
from esphome.const import (
    CONF_ID,
    DEVICE_CLASS_ENERGY,
    DEVICE_CLASS_POWER,
    STATE_CLASS_MEASUREMENT,
    STATE_CLASS_TOTAL_INCREASING,
    UNIT_KILOWATT_HOURS,
    UNIT_WATT,
)

from . import CONF_SYSTEMAIR_ID, SYSTEMAIR_CLIENT_SCHEMA, VALUE_TYPES, systemair_ns
from .helpers import entity_key, schema_args
from .registers import SENSORS, Reg

DEPENDENCIES = ["systemair"]

SystemairSensor = systemair_ns.class_("SystemairSensor", sensor.Sensor)
SystemairPower = systemair_ns.class_("SystemairPower", cg.Component)

_ARGS = ("unit_of_measurement", "accuracy_decimals", "device_class", "state_class", "icon", "entity_category")

_WATT = cv.float_with_unit("power", "(W)?")
CONF_POWER_ID = "power_id"
CONF_ESTIMATED_POWER = "estimated_power"
CONF_ESTIMATED_ENERGY = "estimated_energy"
# Optional split of the energy: heater, and fans plus base. Index into SystemairPower's energy counters.
_ENERGY = {CONF_ESTIMATED_ENERGY: (0, "Estimated energy"), "estimated_heater_energy": (1, "Estimated heater energy"),
           "estimated_fan_energy": (2, "Estimated fan energy")}
CONF_POWER_MODEL = "power_model"
CONF_VOLTAGE = "voltage"
# power_model key -> setter. Every value is optional; the defaults come from the model table in power_model.h.
_POWER_MODEL = {
    "base_power": ("set_base_power", cv.All(_WATT, cv.Range(min=0, max=100))),
    "fan_rated_power": ("set_fan_rated_power", cv.All(_WATT, cv.Range(min=1, max=1000))),
    "fan_rated_rpm": ("set_fan_rated_rpm", cv.int_range(500, 10000)),
    "heater_power": ("set_heater_power", cv.All(_WATT, cv.Range(min=0, max=10000))),
    "heater_duty_scale": ("set_heater_duty_scale", cv.float_range(min=0.5, max=2)),
}

CONFIG_SCHEMA = SYSTEMAIR_CLIENT_SCHEMA.extend(
    {
        **{
            cv.Optional(key): entity_key(reg, sensor.sensor_schema(SystemairSensor, **schema_args(reg, *_ARGS)))
            for key, reg in SENSORS.items()
        },
        cv.GenerateID(CONF_POWER_ID): cv.declare_id(SystemairPower),
        cv.Optional(CONF_ESTIMATED_POWER): entity_key(
            Reg(0, "Estimated power"),
            sensor.sensor_schema(unit_of_measurement=UNIT_WATT, accuracy_decimals=0, device_class=DEVICE_CLASS_POWER,
                                 state_class=STATE_CLASS_MEASUREMENT),
        ),
        **{
            cv.Optional(key): entity_key(
                Reg(0, name),
                sensor.sensor_schema(unit_of_measurement=UNIT_KILOWATT_HOURS, accuracy_decimals=3,
                                     device_class=DEVICE_CLASS_ENERGY, state_class=STATE_CLASS_TOTAL_INCREASING),
            )
            for key, (_, name) in _ENERGY.items()
        },
        cv.Optional(CONF_POWER_MODEL): cv.Schema(
            {
                **{cv.Optional(k): v for k, (_, v) in _POWER_MODEL.items()},
                cv.Optional(CONF_VOLTAGE): cv.use_id(sensor.Sensor),
            }
        ),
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
    if CONF_ESTIMATED_POWER in config or any(key in config for key in _ENERGY):
        power = cg.new_Pvariable(config[CONF_POWER_ID], hub)
        await cg.register_component(power, {})
        if CONF_ESTIMATED_POWER in config:
            cg.add(power.set_power_sensor(await sensor.new_sensor(config[CONF_ESTIMATED_POWER])))
        for key, (index, _) in _ENERGY.items():
            if key in config:
                cg.add(power.set_energy_sensor(index, await sensor.new_sensor(config[key])))
        for key, value in config.get(CONF_POWER_MODEL, {}).items():
            if key == CONF_VOLTAGE:
                cg.add(power.set_voltage_sensor(await cg.get_variable(value)))
            else:
                cg.add(getattr(power, _POWER_MODEL[key][0])(value))
