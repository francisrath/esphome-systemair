"""Systemair SAVE register table.

Addresses are Modbus protocol addresses: the number in Systemair's "SAVE Modbus variable list" minus 1.
Every entity key of the platforms is defined here; a platform only turns rows into config keys.
"""

from dataclasses import dataclass, field


@dataclass(frozen=True)
class Reg:
    address: int
    name: str
    value_type: str = "U_WORD"
    scale: float = 1.0  # entity value = raw * scale
    unit: str | None = None
    device_class: str | None = None
    state_class: str | None = None
    accuracy: int | None = None
    icon: str | None = None
    category: str | None = None  # "config" or "diagnostic"
    options: dict[str, int] = field(default_factory=dict)  # select: label -> raw value
    min: float | None = None
    max: float | None = None
    step: float = 1.0
    bitmask: int = 0xFFFFFFFF


def _temp(address: int, name: str, **kw) -> Reg:
    return Reg(address, name, "S_WORD", scale=0.1, unit="°C", device_class="temperature",
               state_class="measurement", accuracy=1, **kw)


def _pct(address: int, name: str, **kw) -> Reg:
    return Reg(address, name, unit="%", state_class="measurement", accuracy=0, **kw)


SECONDS_TO_DAYS = 1 / 86400
DIAG = "diagnostic"
CONFIG = "config"

SENSORS: dict[str, Reg] = {
    # Temperatures
    "outdoor_air_temperature": _temp(12101, "Outdoor air temperature"),
    "supply_air_temperature": _temp(12102, "Supply air temperature"),
    "room_air_temperature": _temp(12103, "Room air temperature"),
    "extract_air_temperature": _temp(12543, "Extract air temperature"),
    "frost_protection_temperature": _temp(12100, "Frost protection temperature", category=DIAG),
    "overheat_temperature": _temp(12107, "Overheat temperature", category=DIAG),
    "extra_controller_temperature": _temp(12105, "Extra controller temperature", category=DIAG),
    "efficiency_temperature": _temp(12106, "Efficiency temperature", category=DIAG),
    "supply_air_temperature_setpoint": _temp(2053, "Supply air temperature setpoint", category=DIAG),
    # Air quality
    "humidity": Reg(12135, "Humidity", unit="%", device_class="humidity", state_class="measurement", accuracy=0),
    "co2": Reg(12114, "CO2", unit="ppm", device_class="carbon_dioxide", state_class="measurement", accuracy=0),
    "highest_humidity": _pct(1000, "Highest humidity", category=DIAG, icon="mdi:water-percent"),
    "highest_co2": Reg(1001, "Highest CO2", unit="ppm", state_class="measurement", accuracy=0, category=DIAG,
                       icon="mdi:molecule-co2"),
    # Fans
    "supply_fan_speed": Reg(12400, "Supply fan speed", unit="rpm", state_class="measurement", accuracy=0,
                            icon="mdi:fan"),
    "extract_fan_speed": Reg(12401, "Extract fan speed", unit="rpm", state_class="measurement", accuracy=0,
                             icon="mdi:fan"),
    "supply_fan_output": _pct(14000, "Supply fan output", icon="mdi:fan"),
    "extract_fan_output": _pct(14001, "Extract fan output", icon="mdi:fan"),
    "outdoor_compensation": _pct(1254, "Outdoor airflow compensation", category=DIAG, icon="mdi:fan-minus"),
    # Heating and heat recovery
    "heater_output": _pct(14100, "Heater output", icon="mdi:radiator"),
    "heat_exchanger_output": _pct(14102, "Heat exchanger output", icon="mdi:sync"),
    "heater_demand": _pct(2113, "Heater demand", category=DIAG, icon="mdi:radiator"),
    "heat_exchanger_demand": _pct(2140, "Heat exchanger demand", category=DIAG, icon="mdi:sync"),
    "heat_exchanger_limit": _pct(2147, "Heat exchanger limit", category=DIAG, icon="mdi:sync"),
    "temperature_demand": _pct(2055, "Temperature demand", category=DIAG, icon="mdi:thermometer"),
    "triac_output": _pct(2148, "Heater triac output", category=DIAG, icon="mdi:radiator"),
    # Timers
    "filter_remaining": Reg(7004, "Filter time remaining", "U_DWORD_R", scale=SECONDS_TO_DAYS, unit="d",
                            device_class="duration", accuracy=0, icon="mdi:air-filter"),
    "user_mode_remaining": Reg(1110, "User mode time remaining", "U_DWORD_R", unit="s", device_class="duration",
                               accuracy=0, icon="mdi:timer-outline"),
}

# value & bitmask != 0 is "on". Alarm registers read 0 inactive, 1 active, 2 waiting, 3 acknowledged but active.
# Bit 0 is set only for 1 and 3, so "waiting" reads as off: the rotation guard sits there for minutes at low rotor speed.
_ALARM = 0x1
BINARY_SENSORS: dict[str, Reg] = {
    "fans_running": Reg(1350, "Fans running", icon="mdi:fan", bitmask=1),
    "alarm_a": Reg(15900, "Alarm A", bitmask=1, device_class="problem"),
    "alarm_b": Reg(15901, "Alarm B", bitmask=1, device_class="problem"),
    "alarm_c": Reg(15902, "Alarm C", bitmask=1, device_class="problem"),
    **{
        key: Reg(address, name, bitmask=_ALARM, device_class="problem", category=DIAG)
        for key, address, name in (
            ("supply_fan_control_alarm", 15001, "Supply fan control alarm"),
            ("extract_fan_control_alarm", 15008, "Extract fan control alarm"),
            ("frost_protection_alarm", 15015, "Frost protection alarm"),
            ("defrosting_alarm", 15022, "Defrosting alarm"),
            ("supply_fan_rpm_alarm", 15029, "Supply fan RPM alarm"),
            ("extract_fan_rpm_alarm", 15036, "Extract fan RPM alarm"),
            ("frost_protection_sensor_alarm", 15057, "Frost protection sensor alarm"),
            ("outdoor_air_sensor_alarm", 15064, "Outdoor air sensor alarm"),
            ("supply_air_sensor_alarm", 15071, "Supply air sensor alarm"),
            ("room_air_sensor_alarm", 15078, "Room air sensor alarm"),
            ("extract_air_sensor_alarm", 15085, "Extract air sensor alarm"),
            ("extra_controller_sensor_alarm", 15092, "Extra controller sensor alarm"),
            ("efficiency_sensor_alarm", 15099, "Efficiency sensor alarm"),
            ("overheat_sensor_alarm", 15106, "Overheat sensor alarm"),
            ("emergency_thermostat_alarm", 15113, "Emergency thermostat alarm"),
            ("rotation_guard_alarm", 15120, "Rotation guard alarm"),
            ("bypass_damper_alarm", 15127, "Bypass damper alarm"),
            ("secondary_air_alarm", 15134, "Secondary air alarm"),
            ("filter_alarm", 15141, "Filter alarm"),
            ("extra_controller_alarm", 15148, "Extra controller alarm"),
            ("external_stop_alarm", 15155, "External stop alarm"),
            ("humidity_alarm", 15162, "Humidity alarm"),
            ("co2_alarm", 15169, "CO2 alarm"),
            ("low_supply_air_temperature_alarm", 15176, "Low supply air temperature alarm"),
            ("bypass_feedback_alarm", 15183, "Bypass feedback alarm"),
            ("manual_override_alarm", 15501, "Manual override alarm"),
            ("humidity_sensor_alarm", 15508, "Humidity sensor alarm"),
            ("extract_air_sensor_internal_alarm", 15515, "Internal extract air sensor alarm"),
            ("manual_fan_stop_alarm", 15522, "Manual fan stop alarm"),
            ("overheat_temperature_alarm", 15529, "Overheat temperature alarm"),
            ("fire_alarm", 15536, "Fire alarm"),
            ("filter_warning", 15543, "Filter warning"),
        )
    },
}

_LEVELS = {"Off": 0, "Minimum": 1, "Low": 2, "Normal": 3, "High": 4, "Maximum": 5}
_NO_OFF = ("Minimum", "Low", "Normal", "High", "Maximum")


def _levels(*names: str) -> dict[str, int]:
    return {n: _LEVELS[n] for n in names}


def _fan_level(address: int, name: str, *levels: str) -> Reg:
    return Reg(address, name, options=_levels(*levels), icon="mdi:fan", category=CONFIG)


_ACTUATOR = {"0-10 V": 0, "2-10 V": 1, "10-0 V": 2, "10-2 V": 3}
# Free cooling runs at night: the unit only takes 00-08 and 21-23.
_NIGHT_HOURS = {f"{h:02d}": h for h in (*range(9), 21, 22, 23)}

# Writable registers with a fixed set of values. user_mode is special: see select.py.
SELECTS: dict[str, Reg] = {
    "user_mode": Reg(1160, "User mode", icon="mdi:home-thermometer", options={
        "Auto": 0, "Manual": 1, "Crowded": 2, "Refresh": 3, "Fireplace": 4, "Away": 5, "Holiday": 6}),
    "fan_level": Reg(1130, "Fan level", icon="mdi:fan", options=_levels("Off", "Low", "Normal", "High")),
    "crowded_supply_fan_level": _fan_level(1134, "Crowded supply fan level", "Normal", "High", "Maximum"),
    "crowded_extract_fan_level": _fan_level(1135, "Crowded extract fan level", "Normal", "High", "Maximum"),
    "refresh_supply_fan_level": _fan_level(1136, "Refresh supply fan level", "Normal", "High", "Maximum"),
    "refresh_extract_fan_level": _fan_level(1137, "Refresh extract fan level", "Normal", "High", "Maximum"),
    "fireplace_supply_fan_level": _fan_level(1138, "Fireplace supply fan level", "Normal", "High", "Maximum"),
    "fireplace_extract_fan_level": _fan_level(1139, "Fireplace extract fan level", "Minimum", "Low", "Normal"),
    "away_supply_fan_level": _fan_level(1140, "Away supply fan level", "Off", "Minimum", "Low", "Normal"),
    "away_extract_fan_level": _fan_level(1141, "Away extract fan level", "Off", "Minimum", "Low", "Normal"),
    "holiday_supply_fan_level": _fan_level(1142, "Holiday supply fan level", "Off", "Minimum", "Low", "Normal"),
    "holiday_extract_fan_level": _fan_level(1143, "Holiday extract fan level", "Off", "Minimum", "Low", "Normal"),
    "cooker_hood_supply_fan_level": _fan_level(1144, "Cooker hood supply fan level", *_NO_OFF),
    "cooker_hood_extract_fan_level": _fan_level(1145, "Cooker hood extract fan level", *_NO_OFF),
    "vacuum_cleaner_supply_fan_level": _fan_level(1146, "Vacuum cleaner supply fan level", *_NO_OFF),
    "vacuum_cleaner_extract_fan_level": _fan_level(1147, "Vacuum cleaner extract fan level",
                                                   *_NO_OFF),
    "digital_input_1_supply_fan_level": _fan_level(1170, "Digital input 1 supply fan level", *_LEVELS),
    "digital_input_1_extract_fan_level": _fan_level(1171, "Digital input 1 extract fan level", *_LEVELS),
    "digital_input_2_supply_fan_level": _fan_level(1172, "Digital input 2 supply fan level", *_LEVELS),
    "digital_input_2_extract_fan_level": _fan_level(1173, "Digital input 2 extract fan level", *_LEVELS),
    "digital_input_3_supply_fan_level": _fan_level(1174, "Digital input 3 supply fan level", *_LEVELS),
    "digital_input_3_extract_fan_level": _fan_level(1175, "Digital input 3 extract fan level", *_LEVELS),
    "pressure_guard_supply_fan_level": _fan_level(1176, "Pressure guard supply fan level", *_LEVELS),
    "pressure_guard_extract_fan_level": _fan_level(1177, "Pressure guard extract fan level", *_LEVELS),
    "free_cooling_supply_fan_level": _fan_level(4111, "Free cooling supply fan level", "Normal", "High", "Maximum"),
    "free_cooling_extract_fan_level": _fan_level(4112, "Free cooling extract fan level", "Normal", "High", "Maximum"),
    "scheduled_fan_level": Reg(5059, "Scheduled fan level", icon="mdi:calendar-clock", category=CONFIG,
                               options={**_LEVELS, "Demand": 6}),
    "unscheduled_fan_level": Reg(5060, "Unscheduled fan level", icon="mdi:calendar-clock", category=CONFIG,
                                 options={**_LEVELS, "Demand": 6}),
    "good_air_quality_fan_level": _fan_level(1120, "Good air quality fan level", "Low", "Normal"),
    "improving_air_quality_fan_level": _fan_level(1121, "Improving air quality fan level",
                                                  "Normal", "High", "Maximum"),
    "temperature_control_mode": Reg(2030, "Temperature control mode", icon="mdi:thermostat", category=CONFIG,
                                    options={"Supply air": 0, "Room": 1, "Extract air": 2}),
    "airflow_regulation_type": Reg(1273, "Airflow regulation type", category=CONFIG,
                                   options={"Manual": 0, "RPM": 1, "Pressure": 2, "Flow": 3, "External": 4}),
    "outdoor_compensation_type": Reg(1250, "Outdoor compensation type", category=CONFIG,
                                     options={"Supply fan": 0, "Supply and extract fans": 1}),
    "heater_type": Reg(3001, "Heater type", category=CONFIG,
                       options={"None": 0, "Electrical": 1, "Water": 2, "Change-over": 3}),
    "bypass_location": Reg(3002, "Bypass location", category=CONFIG, options={"Supply": 0, "Extract": 1}),
    "heat_exchanger_type": Reg(2132, "Heat exchanger type", category=CONFIG, options={"Rotating": 0, "Plate": 1}),
    "cooler_type": Reg(3013, "Cooler type", category=CONFIG, options={"None": 0, "Water": 1, "Change-over": 2}),
    "extra_controller_mode": Reg(3014, "Extra controller mode", category=CONFIG, options={
        "None": 0, "Preheater": 1, "Heating": 2, "Cooling": 3, "GEO exchanger": 4}),
    "preheater_setting": Reg(2417, "Preheater setting", category=CONFIG, options={"Auto": 0, "Fixed": 1}),
    "heater_actuator": Reg(13020, "Heater actuator", category=CONFIG, options=_ACTUATOR),
    "heat_exchanger_actuator": Reg(13021, "Heat exchanger actuator", category=CONFIG, options=_ACTUATOR),
    "cooler_actuator": Reg(13022, "Cooler actuator", category=CONFIG, options=_ACTUATOR),
    "extra_controller_actuator": Reg(13023, "Extra controller actuator", category=CONFIG, options=_ACTUATOR),
    "change_over_actuator": Reg(13024, "Change-over actuator", category=CONFIG, options=_ACTUATOR),
    "free_cooling_start_hour": Reg(4105, "Free cooling start hour", category=CONFIG, options=_NIGHT_HOURS),
    "free_cooling_end_hour": Reg(4107, "Free cooling end hour", category=CONFIG, options=_NIGHT_HOURS),
    "modbus_baud_rate": Reg(17001, "Modbus baud rate", category=CONFIG, options={
        str(b): i for i, b in enumerate((1200, 2400, 4800, 9600, 14400, 19200, 28800, 38400, 57600, 76800, 115200))}),
    "modbus_parity": Reg(17002, "Modbus parity", category=CONFIG, options={"None": 0, "Even": 1, "Odd": 2}),
}


def _num(address: int, name: str, mn: float, mx: float, unit: str | None = None, scale: float = 1.0,
          step: float = 1.0, value_type: str = "U_WORD", icon: str | None = None,
          device_class: str | None = None) -> Reg:
    return Reg(address, name, value_type, scale=scale, unit=unit, min=mn, max=mx, step=step, icon=icon,
               category=CONFIG, device_class=device_class)


def _tnum(address: int, name: str, mn: float, mx: float, step: float = 0.5) -> Reg:
    return _num(address, name, mn, mx, "°C", 0.1, step, "S_WORD", device_class="temperature")


NUMBERS: dict[str, Reg] = {
    "temperature_setpoint": Reg(2000, "Temperature setpoint", "S_WORD", scale=0.1, unit="°C", min=12, max=30,
                                step=1, icon="mdi:thermometer", device_class="temperature"),
    "filter_period": _num(7000, "Filter period", 3, 15, "months", icon="mdi:air-filter"),
    # User mode durations
    "holiday_duration": _num(1100, "Holiday duration", 1, 365, "d", icon="mdi:timer-cog-outline"),
    "away_duration": _num(1101, "Away duration", 1, 72, "h", icon="mdi:timer-cog-outline"),
    "fireplace_duration": _num(1102, "Fireplace duration", 1, 60, "min", icon="mdi:timer-cog-outline"),
    "refresh_duration": _num(1103, "Refresh duration", 1, 240, "min", icon="mdi:timer-cog-outline"),
    "crowded_duration": _num(1104, "Crowded duration", 1, 8, "h", icon="mdi:timer-cog-outline"),
    "holiday_input_off_delay": _num(1180, "Holiday input off delay", 0, 365, "d"),
    "away_input_off_delay": _num(1181, "Away input off delay", 0, 72, "h"),
    "fireplace_input_off_delay": _num(1182, "Fireplace input off delay", 0, 60, "min"),
    "refresh_input_off_delay": _num(1183, "Refresh input off delay", 0, 240, "min"),
    "crowded_input_off_delay": _num(1184, "Crowded input off delay", 0, 8, "h"),
    "digital_input_1_off_delay": _num(1187, "Digital input 1 off delay", 0, 240, "min"),
    "digital_input_2_off_delay": _num(1188, "Digital input 2 off delay", 0, 240, "min"),
    "digital_input_3_off_delay": _num(1189, "Digital input 3 off delay", 0, 240, "min"),
    # Temperature offsets
    "crowded_temperature_offset": _tnum(1150, "Crowded temperature offset", -10, 0),
    "eco_heater_offset": _tnum(2503, "ECO heater offset", 0, 10),
    "scheduled_temperature_offset": _tnum(5000, "Scheduled temperature offset", -10, 0),
    "unscheduled_temperature_offset": _tnum(5001, "Unscheduled temperature offset", -10, 0),
    # Demand control
    "humidity_demand_p_band": _num(1030, "Humidity demand P-band", 1, 100, "%"),
    "humidity_demand_i_time": _num(1031, "Humidity demand I-time", 0, 120, "s"),
    "humidity_demand_setpoint_summer": _num(1032, "Humidity demand setpoint summer", 10, 100, "%"),
    "humidity_demand_setpoint_winter": _num(1033, "Humidity demand setpoint winter", 10, 100, "%"),
    "co2_demand_p_band": _num(1040, "CO2 demand P-band", 50, 2000, "ppm"),
    "co2_demand_i_time": _num(1041, "CO2 demand I-time", 0, 120, "s"),
    "co2_demand_setpoint": _num(1042, "CO2 demand setpoint", 100, 2000, "ppm"),
    # Fan regulation and outdoor compensation
    "fan_regulation_p_band": _num(1270, "Fan regulation P-band", 1, 3000),
    "fan_regulation_i_time": _num(1271, "Fan regulation I-time", 0, 240, "s"),
    "winter_compensation_max": _num(1251, "Winter compensation max", 0, 50, "%"),
    "winter_compensation_max_temperature": _tnum(1253, "Winter compensation max temperature", -30, 0),
    "winter_compensation_start_temperature": _tnum(1255, "Winter compensation start temperature", -30, 0),
    "summer_compensation_start_temperature": _tnum(1256, "Summer compensation start temperature", 15, 30),
    "summer_compensation_max_temperature": _tnum(1257, "Summer compensation max temperature", 15, 40),
    "summer_compensation_max": _num(1258, "Summer compensation max", 0, 50, "%"),
    # Temperature control
    "cascade_p_band": _num(2010, "Cascade P-band", 1, 60, "°C", 0.1, 0.1),
    "cascade_i_time": _num(2011, "Cascade I-time", 0, 240, "s"),
    "cascade_min_supply_setpoint": _tnum(2020, "Cascade min supply setpoint", 12, 40),
    "cascade_max_supply_setpoint": _tnum(2021, "Cascade max supply setpoint", 12, 40),
    "temperature_control_p_band": _num(2040, "Temperature control P-band", 1, 60, "°C", 0.1, 0.1),
    "temperature_control_i_time": _num(2041, "Temperature control I-time", 0, 240, "s"),
    # Heater, heat exchanger, cooler
    "heater_output_at_0": _num(2110, "Heater output at 0%", 0, 100, "%"),
    "heater_output_at_100": _num(2111, "Heater output at 100%", 0, 100, "%"),
    "heater_pump_start_temperature": _tnum(2112, "Heater pump start temperature", 0, 20),
    "heater_pump_stop_delay": _num(2121, "Heater pump stop delay", 0, 60, "min"),
    "heat_exchanger_output_at_0": _num(2130, "Heat exchanger output at 0%", 0, 100, "%"),
    "heat_exchanger_output_at_100": _num(2131, "Heat exchanger output at 100%", 0, 100, "%"),
    "humidity_transfer_p_band": _num(2200, "Humidity transfer P-band", 0.1, 4, "g/kg", 0.1, 0.1),
    "humidity_transfer_i_time": _num(2201, "Humidity transfer I-time", 0, 120, "s"),
    "humidity_transfer_setpoint": _num(2202, "Humidity transfer setpoint", 45, 100, "%"),
    "cooler_output_at_0": _num(2300, "Cooler output at 0%", 0, 100, "%"),
    "cooler_output_at_100": _num(2301, "Cooler output at 100%", 0, 100, "%"),
    "cooling_limit": _tnum(2314, "Cooling limit", 0, 10),
    "cooler_outdoor_interlock": _tnum(2315, "Cooler outdoor air interlock", 0, 20),  # the unit ignores writes above 20 °C
    "cooler_pump_stop_delay": _num(2316, "Cooler pump stop delay", 0, 60, "min"),
    # Extra controller
    "extra_controller_p_band": _num(2400, "Extra controller P-band", 1, 60, "°C", 0.1, 0.1),
    "extra_controller_i_time": _num(2401, "Extra controller I-time", 0, 240, "s"),
    "extra_controller_setpoint": _tnum(2402, "Extra controller setpoint", -30, 40),
    "extra_controller_pump_start_temperature": _tnum(2403, "Extra controller pump start temperature", 0, 20),
    "extra_controller_pump_stop_delay": _num(2404, "Extra controller pump stop delay", 0, 60, "min"),
    "geo_preheater_setpoint": _tnum(2419, "GEO preheater setpoint", -30, 10),
    "geo_preheater_activation_temperature": _tnum(2420, "GEO preheater activation temperature", -30, 0),
    "geo_precooler_setpoint": _tnum(2421, "GEO precooler setpoint", 10, 30),
    "geo_precooler_activation_temperature": _tnum(2422, "GEO precooler activation temperature", 15, 30),
    "change_over_pump_start_temperature": _tnum(2450, "Change-over pump start temperature", 0, 20),
    "change_over_pump_stop_delay": _num(2451, "Change-over pump stop delay", 0, 60, "min"),
    # Free cooling
    "free_cooling_outdoor_high_limit": _tnum(4102, "Free cooling outdoor high limit", 7, 30),
    "free_cooling_outdoor_low_limit": _tnum(4103, "Free cooling outdoor low limit", 7, 30),
    "free_cooling_room_cancel_temperature": _tnum(4104, "Free cooling room cancel temperature", 12, 30),
    "free_cooling_start_minute": _num(4106, "Free cooling start minute", 0, 59, "min"),
    "free_cooling_end_minute": _num(4108, "Free cooling end minute", 0, 59, "min"),
    # Pressure and flow
    "supply_fan_k_factor": _num(14400, "Supply fan K-factor", 0, 1000),
    "extract_fan_k_factor": _num(14401, "Extract fan K-factor", 0, 1000),
    "supply_pressure_at_0v": _num(12700, "Supply pressure at 0 V", 0, 500, "Pa"),
    "supply_pressure_at_10v": _num(12701, "Supply pressure at 10 V", 0, 2500, "Pa"),
    "extract_pressure_at_0v": _num(12800, "Extract pressure at 0 V", 0, 500, "Pa"),
    "extract_pressure_at_10v": _num(12801, "Extract pressure at 10 V", 0, 2500, "Pa"),
    "supply_flow_alarm_limit": _num(12601, "Supply flow alarm limit", 0, 100, "%"),
    "supply_pressure_alarm_limit": _num(12602, "Supply pressure alarm limit", 0, 50, "Pa"),
    "extract_flow_alarm_limit": _num(12603, "Extract flow alarm limit", 0, 100, "%"),
    "extract_pressure_alarm_limit": _num(12604, "Extract pressure alarm limit", 0, 50, "Pa"),
}

SWITCHES: dict[str, Reg] = {
    key: Reg(address, name, bitmask=1, category=CONFIG, icon=icon)
    for key, address, name, icon in (
        ("eco_mode", 2504, "ECO mode", "mdi:leaf"),
        ("free_cooling", 4100, "Free cooling", "mdi:snowflake"),
        ("humidity_demand_control", 1034, "Humidity demand control", "mdi:water-percent"),
        ("co2_demand_control", 1043, "CO2 demand control", "mdi:molecule-co2"),
        ("cooling_recovery", 2133, "Cooling recovery", "mdi:sync"),
        ("humidity_transfer_control", 2203, "Humidity transfer control", "mdi:water-sync"),
        ("passive_house", 2262, "Passive house", "mdi:home-lightning-bolt-outline"),
        ("manual_fan_stop_allowed", 1352, "Manual fan stop allowed", "mdi:fan-off"),
        ("automatic_daylight_saving", 6006, "Automatic daylight saving time", "mdi:clock-outline"),
    )
}
