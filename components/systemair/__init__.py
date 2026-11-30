from esphome import pins
import esphome.codegen as cg
from esphome.components import uart
import esphome.config_validation as cv
from esphome.const import CONF_ADDRESS, CONF_BAUD_RATE, CONF_FLOW_CONTROL_PIN, CONF_ID, CONF_UART_ID
import esphome.final_validate as fv

CODEOWNERS = ["@francisrath"]
DEPENDENCIES = ["uart"]
MULTI_CONF = True

CONF_SYSTEMAIR_ID = "systemair_id"
CONF_AUTO_CONFIGURE = "auto_configure"
CONF_PORT = "port"
CONF_PANEL_ADDRESS = "panel_address"
CONF_REPLY_TIMEOUT = "reply_timeout"

systemair_ns = cg.esphome_ns.namespace("systemair")
Systemair = systemair_ns.class_("Systemair", cg.PollingComponent, uart.UARTDevice)
ValueType = systemair_ns.enum("ValueType")
VALUE_TYPES = {
    "U_WORD": ValueType.VALUE_U16,
    "S_WORD": ValueType.VALUE_S16,
    "U_DWORD_R": ValueType.VALUE_U32_LOW_FIRST,
}
Port = systemair_ns.enum("Port", is_class=True)
PORTS = {"auto": Port.AUTO, "modbus": Port.MODBUS, "panel": Port.PANEL}

CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(Systemair),
            # auto: listen at start-up and pick the panel bus if there is traffic, else the external Modbus port.
            cv.Optional(CONF_PORT, default="auto"): cv.enum(PORTS, lower=True),
            cv.Optional(CONF_FLOW_CONTROL_PIN): pins.gpio_output_pin_schema,
            # External Modbus port: the unit's slave address, reply timeout and auto-configuration.
            cv.Optional(CONF_ADDRESS, default=1): cv.int_range(1, 247),
            cv.Optional(CONF_REPLY_TIMEOUT, default="100ms"): cv.All(
                cv.positive_time_period_milliseconds, cv.Range(max=cv.TimePeriod(milliseconds=2000))
            ),
            cv.Optional(CONF_AUTO_CONFIGURE, default=True): cv.boolean,
            # Panel bus: our address on it. Default: the first free one, from 3 up.
            cv.Optional(CONF_PANEL_ADDRESS): cv.one_of(*range(2, 14), 15, int=True),
        }
    )
    .extend(cv.polling_component_schema("10s"))
    .extend(uart.UART_DEVICE_SCHEMA),
    # Tested on ESP32 only; the UART is reconfigured at run time, which needs ESP-IDF or Arduino on ESP32.
    cv.only_on_esp32,
    cv.require_esphome_version(2026, 11, 0),
)

# Modbus port baud rates the unit supports (register 17001 index 0-10).
SUPPORTED_BAUD_RATES = (1200, 2400, 4800, 9600, 14400, 19200, 28800, 38400, 57600, 76800, 115200)


def _final_validate(config):
    uart.final_validate_device_schema("systemair", require_tx=True, require_rx=True)(config)
    uart_config = next(
        (u for u in fv.full_config.get().get("uart", []) if u[CONF_ID] == config[CONF_UART_ID]), None
    )
    if (
        config[CONF_AUTO_CONFIGURE]
        and config[CONF_PORT] != "panel"
        and uart_config is not None
        and uart_config[CONF_BAUD_RATE] not in SUPPORTED_BAUD_RATES
    ):
        raise cv.Invalid(
            f"auto_configure needs a uart baud_rate the unit supports: {', '.join(map(str, SUPPORTED_BAUD_RATES))}"
        )


FINAL_VALIDATE_SCHEMA = _final_validate

# Entity platforms of this component use this to refer to the hub.
SYSTEMAIR_CLIENT_SCHEMA = cv.Schema({cv.GenerateID(CONF_SYSTEMAIR_ID): cv.use_id(Systemair)})


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    await uart.register_uart_device(var, config)
    cg.add(var.set_port(config[CONF_PORT]))
    cg.add(var.set_address(config[CONF_ADDRESS]))
    cg.add(var.set_reply_timeout(config[CONF_REPLY_TIMEOUT].total_milliseconds))
    cg.add(var.set_auto_configure(config[CONF_AUTO_CONFIGURE]))
    if CONF_PANEL_ADDRESS in config:
        cg.add(var.set_panel_address(config[CONF_PANEL_ADDRESS]))
    if CONF_FLOW_CONTROL_PIN in config:
        cg.add(var.set_flow_control_pin(await cg.gpio_pin_expression(config[CONF_FLOW_CONTROL_PIN])))
