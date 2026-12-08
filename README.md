# esphome-systemair

ESPHome external component for Systemair SAVE ventilation units (VSR, VTR, VTC; sold as Villavent in Norway), on the unit's Modbus RTU port or on its panel bus (the RJ sockets the control panel and SAVE CONNECT use). It finds out which one it is wired to.

![Home Assistant talks to an ESP32 running ESPHome over Wi-Fi; the ESP32 connects through RS-485 to either the unit's external Modbus port or its panel bus, shared with the control panel.](docs/overview.svg)

No SAVE CONNECT (IAM) or other Systemair accessory is needed. Plug the ESP into a free RJ socket of the panel bus, or wire it to the Modbus screw terminals, and it works out which one it is on. The panel bus needs no setup on the unit. On the Modbus port it finds the port's settings and sets them to yours, which also turns on a port that is switched off. The RJ socket also carries the unit's 24 V supply, so check the pinout before connecting a board that wasn't made for it (see [Wiring](#wiring)).

- One `climate` entity for the everyday controls: temperature setpoint, fan speed and user modes.
- Optional keys for every function of the unit: 25 sensors, 36 binary sensors (alarms), 48 selects, 80 numbers, 9 switches and a filter reset button. Only the keys you list are created.
- Writes only when a value changes. Some writes act even when the value is the same, such as restarting the filter timer or reapplying the port settings.
- Auto-configuration (on by default): a start-up check that finds the unit on any baud rate and parity and sets its port to your settings. This also turns on a port that is switched off (slave address 0). Set `auto_configure: false` to never change the unit's port settings.

Not affiliated with Systemair. Work in progress, tested on one SAVE VSR 500.

## Hardware

Any ESP32 with an RS-485 transceiver works (ESP32 only, ESPHome 2026.11 or newer). The transceiver's DE/RE pin goes to `flow_control_pin`.

- **Open board (in progress):** a small board made for this, powered from the unit's 24 V, with an RJ socket for the panel bus and screw terminals for the Modbus port: [systemair-rs485-board](https://github.com/francisrath/systemair-rs485-board).
- **Off the shelf:** the [Waveshare ESP32-S3-RS485-CAN](https://www.waveshare.com/esp32-s3-rs485-can.htm) is what this component was developed and tested on. Its RS-485 transceiver sits on GPIO17 (TX), GPIO18 (RX) and GPIO21 (DE):

  ```yaml
  esp32:
    board: esp32-s3-devkitc-1
    framework:
      type: esp-idf

  uart:
    id: uart_bus
    tx_pin: GPIO17
    rx_pin: GPIO18
    baud_rate: 115200
    rx_buffer_size: 1024

  systemair:
    uart_id: uart_bus
    flow_control_pin: GPIO21
  ```

### Wiring

The two ports are on different connectors: the panel bus is only on the RJ22 socket, and the external Modbus port is only on the screw terminals in the termination box. Both carry the same four wires, so the ESP can take its power from the unit's 24 V on either:

| | GND | +24 V | RS-485 B | RS-485 A |
|---|---|---|---|---|
| Panel bus, RJ22 (4P4C) socket | pin 1 | pin 2 | pin 3 | pin 4 |
| External Modbus port, screw terminals in the termination box | GND | +24 V | B | A |

Use a straight 1:1 cable for the RJ22 socket. This pinout is from a SAVE VSR 500; check it on other models before connecting, because a swapped wire puts 24 V on the RS-485 pins. The Waveshare board above runs on the unit's 24 V with all four wires connected, on either port.

**Measure before you connect the board.** With the unit powered and the board not yet connected, measure at the end of the cable that goes into the board, not only at the socket. Many ready-made RJ cables are reversed (pin 1 to pin 4), and a reversed cable swaps +24 V and GND with the data pair.

1. Set a multimeter to DC volts, with a range of at least 30 V.
2. Black probe on the GND wire (pin 1), red probe on the +24 V wire (pin 2): it should read about +24 V. A negative reading means the wires are the other way round. A reading near 0 V means you are on the wrong pins, or the cable is reversed.
3. Keep the black probe on GND and touch B (pin 3), then A (pin 4): each should read a few volts at most. 24 V on either one means the cable is reversed or miswired.
4. Only connect the board once all three readings are right, and match its GND, 24 V, B and A terminals to the same wires.

## Use

```yaml
external_components:
  - source: github://francisrath/esphome-systemair

uart:
  id: uart_bus
  tx_pin: GPIO17
  rx_pin: GPIO18
  baud_rate: 115200
  rx_buffer_size: 1024  # the panel bus is busy

systemair:
  uart_id: uart_bus
  flow_control_pin: GPIO21  # the RS-485 transceiver's DE/RE pin

climate:
  - platform: systemair
    name: Ventilation

sensor:
  - platform: systemair
    supply_air_temperature:
    extract_air_temperature:
```

A key on its own uses the default name below. Any key takes the usual entity options, for example `name:` in your own language:

```yaml
sensor:
  - platform: systemair
    supply_air_temperature:
      name: Tilluft
```

[`example.yaml`](example.yaml) is a complete config; [`example.no.yaml`](example.no.yaml) is the same with Norwegian names.

## Hub: `systemair`

| option | default | |
|---|---|---|
| `uart_id` | | the `uart` wired to the unit, through an RS-485 transceiver |
| `flow_control_pin` | | the transceiver's DE/RE pin; leave out for auto-direction transceivers |
| `port` | auto | `auto`, `modbus` (the external Modbus port) or `panel` (the panel bus) |
| `update_interval` | 10s | how often entities are polled; entities only publish when their value changes, so a short interval doesn't flood the log or Home Assistant |
| `address` | 1 | external port: the unit's slave ID |
| `reply_timeout` | 100ms | external port: how long to wait for a reply |
| `auto_configure` | true | external port: at start-up, if the unit doesn't answer, set its port to the `uart` and `address` settings |
| `panel_address` | first free | panel bus: our address on the bus, 2–13 or 15 |

The component talks Modbus RTU itself, so there is no `modbus:` block. Only the `uart` pins matter on the panel bus: it always runs at 115200 8E1.

### Which port

With `port: auto` the hub listens at start-up. The external port is silent until spoken to, so a single panel-bus packet decides it. With a control panel on the bus that takes a moment; a board alone on the panel bus waits for the unit's next poll of a free address, which can take about 10 s. After 12 s of silence it uses the external port, so on the external port `port: modbus` saves that wait at every start.

On the panel bus the hub joins like a SAVE CONNECT module: it waits for the unit to offer the free address a turn (it sweeps free addresses about every 10 s), then gets a turn every few milliseconds and sends one request per turn. Each poll is one bulk read (the control panel's fc 0x41, up to 262 registers), so all entities update together. Nothing needs setting up on the unit, so this also works when the external port is off. Give the `uart` an `rx_buffer_size` of 1024 or more, because the bus is busy. The `modbus_status` text sensor shows `OK (panel bus, address 3)`.

The log shows what other devices on the panel bus write, so you can see which register a button on the control panel changes: `Panel bus: device 14 sent 01 06 04 6A 00 03` is the control panel (bus address 14) setting the fan level (1130, `0x046A`) to Normal.

### Writes

Some writes act even when the value doesn't change: writing the filter period (7000) restarts the filter timer, and writing the port settings (17000–17002) reapplies them, which can drop a request in flight. So the hub compares each write with the last value it read from that register, and skips it when they're the same. A register that isn't polled is read first. The unit itself saves settings to flash only when they change. The user mode request (1161) and the filter reset button always write, because the write is the trigger.

The comparison uses the last poll. If the value was changed on the control panel since then, a write back to the old value looks unnecessary and is skipped; set it again after the next poll.

### External port: start-up check and auto-configuration

On the panel bus the hub never touches the Modbus port's settings; this check and auto-configuration only run on the external port. There, at every start the hub holds back polling and reads one register. If the unit doesn't answer and `auto_configure` is on, it tries all 33 baud rate and parity combinations, most likely first. For each one it broadcasts (slave address 0) the slave ID, the parity and the baud rate. The unit accepts broadcast writes whatever its own address is. Some units leave the factory at slave address 0, which never answers, so this is also how such a port gets turned on. Then it reads the unit model and starts polling. A full sweep takes under half a minute.

Broadcasts reach every device on the RS-485 line. Turn `auto_configure` off if the unit's Modbus port shares its line with other devices, since they would receive the writes to 17000–17002 too.

What happened is logged and published to the `modbus_status` text sensor, because log lines from before the device connects to Home Assistant are lost:

```
Found unit on ID=0 or unknown, baud=57600, parity=even (or the other of even/odd). Set to ID=1, baud=115200, parity=none
```

The old slave ID can't be known, because a broadcast never reveals it. Even and odd parity can't be told apart, because the unit ignores the parity bit's value.

## Climate

| Home Assistant | unit |
|---|---|
| target temperature | temperature setpoint, 12 to 30 °C |
| current temperature | `current_temperature:` `supply` (default), `extract`, `room` or `outdoor` |
| fan mode Off / Low / Medium / High | manual fan level Off / Low / Normal / High; also switches the unit to Manual |
| preset Away | user mode Away |
| custom presets | Auto, Manual, Crowded, Refresh, Fireplace, Holiday |

Home Assistant translates the fan modes and the Away preset into your language. The custom presets show as written.

The unit only holds Auto while humidity or CO2 demand control is on (`humidity_demand_control`, `co2_demand_control`), a week schedule is active, or the airflow regulation type is External; otherwise it drops back to Manual within seconds. So the Auto preset is only offered while one of those is on (Home Assistant picks up a change after it reconnects), and a request for Auto, from the climate entity or the `user_mode` select, is refused while none is.

A temperature sensor that isn't fitted reads 0.0 °C rather than unavailable, and a broken one holds its last value.

Fan mode Off is only offered when manual fan stop is allowed in the unit's settings (Home Assistant picks up a change after it reconnects). Fan mode
shows the manual fan level, which is what the unit runs at in Manual mode. Modes started by the unit's inputs (cooker
hood, vacuum cleaner, digital inputs, pressure guard) show no preset.

## CO2 and other sensors in Home Assistant

The unit can't take a sensor value over Modbus: its CO2 and humidity demand control only read sensors wired to the unit itself. For CO2, either wire a 0–10 V CO2 transmitter to one of the unit's analog inputs and set it up in the service menu, or let Home Assistant act on a CO2 sensor it already has, for example by raising the fan level:

```yaml
automation:
  - alias: "Ventilation: more air on high CO2"
    trigger:
      - platform: numeric_state
        entity_id: sensor.living_room_co2
        above: 1000
    action:
      - action: climate.set_fan_mode
        target:
          entity_id: climate.ventilation
        data:
          fan_mode: high
  - alias: "Ventilation: back to normal when CO2 drops"
    trigger:
      - platform: numeric_state
        entity_id: sensor.living_room_co2
        below: 800
        for: "00:10:00"
    action:
      - action: climate.set_fan_mode
        target:
          entity_id: climate.ventilation
        data:
          fan_mode: medium
```

The gap between 1000 and 800 ppm, and the 10 minutes, keep it from switching back and forth. Changing the fan mode also puts the unit in Manual. To leave the unit in its own mode instead, use a timed mode such as Crowded or Refresh (`climate.set_preset_mode`), which ends by itself.

## Keys

Register numbers are protocol addresses: Systemair's *SAVE Modbus variable list* number minus 1.

### `text_sensor`

| key | default name |
|---|---|
| `model` | Model |
| `modbus_status` | Modbus status |

### `sensor`

| key | default name | register | |
|---|---|---|---|
| `outdoor_air_temperature` | Outdoor air temperature | 12101 | °C |
| `supply_air_temperature` | Supply air temperature | 12102 | °C |
| `room_air_temperature` | Room air temperature | 12103 | °C |
| `extract_air_temperature` | Extract air temperature | 12543 | °C |
| `frost_protection_temperature` | Frost protection temperature | 12100 | °C |
| `overheat_temperature` | Overheat temperature | 12107 | °C |
| `extra_controller_temperature` | Extra controller temperature | 12105 | °C |
| `efficiency_temperature` | Efficiency temperature | 12106 | °C |
| `supply_air_temperature_setpoint` | Supply air temperature setpoint | 2053 | °C |
| `humidity` | Humidity | 12135 | % |
| `co2` | CO2 | 12114 | ppm |
| `highest_humidity` | Highest humidity | 1000 | % |
| `highest_co2` | Highest CO2 | 1001 | ppm |
| `supply_fan_speed` | Supply fan speed | 12400 | rpm |
| `extract_fan_speed` | Extract fan speed | 12401 | rpm |
| `supply_fan_output` | Supply fan output | 14000 | % |
| `extract_fan_output` | Extract fan output | 14001 | % |
| `outdoor_compensation` | Outdoor airflow compensation | 1254 | % |
| `heater_output` | Heater output | 14100 | % |
| `heat_exchanger_output` | Heat exchanger output | 14102 | % |
| `heater_demand` | Heater demand | 2113 | % |
| `heat_exchanger_demand` | Heat exchanger demand | 2140 | % |
| `heat_exchanger_limit` | Heat exchanger limit | 2147 | % |
| `temperature_demand` | Temperature demand | 2055 | % |
| `triac_output` | Heater triac output | 2148 | % |
| `filter_remaining` | Filter time remaining | 7004 | d |
| `user_mode_remaining` | User mode time remaining | 1110 | s |
| `estimated_power` | Estimated power | see below | W |
| `estimated_energy` | Estimated energy | see below | kWh |
| `estimated_heater_energy` | Estimated heater energy | see below | kWh |
| `estimated_fan_energy` | Estimated fan energy | see below | kWh |

#### Heating and heat recovery

One temperature controller sets `temperature_demand`, 0–100 %. Each actuator maps a band of it to 0–100 % output: the heat exchanger from `heat_exchanger_output_at_0` to `_at_100` (2130/2131), the heater from `heater_output_at_0` to `_at_100` (2110/2111). On a VSR 500 these are 25–60 % and 65–100 %, so the heater starts only after the exchanger's demand is full.

`heat_exchanger_demand` is what the controller asks of a rotary exchanger; `heat_exchanger_output` is the lower of that and `heat_exchanger_limit`. With `humidity_transfer_control` on, the limit falls with outdoor temperature (on a VSR 500: 100 % above about 12 °C, 67 % at 2 °C, about 46 % at −10 °C), so the heater can run while the exchanger is below 100 %. That is by design, not a fault.

#### Estimated power and energy

The unit has no power meter, so `estimated_power` calculates the power from what it does read:

```
P = base + fan power × ((supply rpm / rated rpm)³ + (extract rpm / rated rpm)³) + heater power × heater triac output %
```

Fan power follows the cube of the fan speed. On a VSR 500 with a plug-in power meter this was within 2.5 % from 2100 to 4080 rpm (61 W at Low, 186 W at High, 348 W at Refresh). It covers the fans, the controller with one panel and the ESP board, and the electric after-heater. It leaves out the heat-exchanger motor (a few watts) and anything outside the unit, such as a duct preheater.

The heater switches its full power on at the start of each minute of the unit's clock, for 0.6 s per % of the triac output at that moment. So the estimate reads the triac output at the start of each minute (the clock's seconds are polled too) and uses that value % for the minute. The triac output dips after each pulse as the heated air reaches the sensor, so its average understates the on-time; if the unit's clock can't be read, the estimate uses the average times `heater_duty_scale` (1.2, measured on a VSR 500), capped at full power. With the default 10 s poll the value is read up to 10 s after the pulse start; a shorter `update_interval` reads it closer. The power sensor shows the average, not the pulses: the aim is a correct average over a minute or more, and so correct energy, not the power from second to second. The heater is resistive and rated at 230 V, so ±2 % mains voltage gives about ±4 % heater power. On a VSR 500 at 235 V the heater drew about 1750 W, not 1670 W. If a voltage sensor is available, set it as `voltage` and the heater power follows it (see below).

`estimated_energy` adds the power up on the ESP at every poll and keeps the total in flash, so it survives restarts and doesn't depend on how often Home Assistant gets updates. It's a `total_increasing` sensor, ready for the Energy dashboard. Time when the unit doesn't answer isn't counted. Most setups only need `estimated_energy`. If you want to see the split, for example as individual devices on the Energy dashboard, `estimated_heater_energy` counts the after-heater and `estimated_fan_energy` the fans plus the base; together they make up `estimated_energy` (from the moment they are added).

How close it gets, on a VSR 500 next to a plug-in power meter, a full day of ordinary use, including a short spell in fireplace mode:

![Hourly average power: the plug meter and both estimates follow each other closely. Over 24 hours the voltage-scaled estimate is 1.9 % high and the 230 V estimate 1.1 % low.](docs/power-estimate-vs-plug.svg)

| | Energy, 24 h | vs the meter |
|---|---|---|
| Plug-in meter | 3.768 kWh | |
| Estimate, heater scaled to the mains voltage | 3.840 kWh | +1.9 % |
| Estimate, heater at its 230 V rating | 3.727 kWh | −1.1 % |

<details><summary>Hourly averages, W (2–3 Dec 2026, local time)</summary>

| Hour | Meter | Voltage-scaled | At 230 V | Mains voltage |
|---|---|---|---|---|
| 17:00 | 289 | 306 | 295 | 236 V |
| 18:00 | 158 | 158 | 152 | 237 V |
| 19:00 | 151 | 154 | 149 | 237 V |
| 20:00 | 158 | 162 | 156 | 238 V |
| 21:00 | 153 | 159 | 153 | 237 V |
| 22:00 | 182 | 185 | 180 | 238 V |
| 23:00 | 195 | 192 | 187 | 236 V |
| 00:00 | 154 | 156 | 152 | 236 V |
| 01:00 | 154 | 159 | 154 | 236 V |
| 02:00 | 152 | 155 | 150 | 237 V |
| 03:00 | 151 | 150 | 145 | 238 V |
| 04:00 | 158 | 159 | 153 | 238 V |
| 05:00 | 159 | 161 | 156 | 236 V |
| 06:00 | 161 | 164 | 160 | 234 V |
| 07:00 | 234 | 238 | 232 | 234 V |
| 08:00 | 149 | 152 | 148 | 236 V |
| 09:00 | 137 | 143 | 138 | 237 V |
| 10:00 | 136 | 139 | 134 | 238 V |
| 11:00 | 131 | 136 | 131 | 238 V |
| 12:00 | 118 | 121 | 117 | 237 V |
| 13:00 | 112 | 115 | 113 | 234 V |
| 14:00 | 152 | 152 | 150 | 232 V |
| 15:00 | 132 | 130 | 129 | 232 V |
| 16:00 | 92 | 94 | 94 | 231 V |

</details>

Both are within a few percent. The 230 V line is calculated afterwards from the same data with the voltage scaling taken out. Here the voltage came from a solar inverter, not at the unit, which may be why scaling to it read a little high.

The values come from the model name the unit reports:

| Model | Fan power per fan | Heater | Source |
|---|---|---|---|
| VSR 500 | 169 W, rated speed 4020 rpm | 1670 W | measured |
| VSR 200 / 400 / 700 | 81 / 169 / 170 W | 1000 / 1670 / 1670 W | data sheet |
| VSR 150, 300 | 86, 83 W | 500, 1670 W | data sheets disagree (150), third party (300) |
| VTR 100 / 150 / 250 / 275 / 350 / 500 / 700 | 35 / 86 / 81 / 81 / 169 / 170 / 169 W | 0 / 500 / 500 / 500 / 1670 / 1670 / 0 W | data sheet |
| VTR 200, 300 | 86, 88 W | 500, 1670 W | third party |
| VTC 200 / 300 / 500 / 500 E / 700 | 81 / 85 / 170 / 85 / 170 W | 0 W | data sheet |
| VSC 100 / 200 / 300 | 27 / 83 / 115 W | 0 W | data sheet |

The base is 13 W for every model. A heater of 0 W means the model has none as standard (a water coil, or an accessory). When the unit's heater type isn't Electrical, the heater counts as 0 W whatever the table says. An unknown model gets 13 W base, 100 W per fan and no heater, with a warning in the log; please report the model name it shows.

Only the VSR 500 has a known rated speed. On other models the component notes the fan speed after 30 s at full output (Refresh, for example) and keeps it in flash. Until then it estimates fan power from the output %, which is less exact.

Any value can be set in yaml, and wins over the table:

```yaml
sensor:
  - platform: systemair
    estimated_power:
    estimated_energy:
    power_model:
      base_power: 15 W        # a touch panel or SAVE CONNECT adds 1-2 W each
      fan_rated_power: 169 W  # per fan
      fan_rated_rpm: 4020
      heater_power: 1000 W    # 0 for no electric heater
      heater_duty_scale: 1.2  # heater on-time / average triac output %, when the unit clock is not available
      voltage: mains_voltage  # a voltage sensor; the heater power is scaled from 230 V
```

The unit doesn't measure mains voltage, but a meter elsewhere often does, and Home Assistant can pass it on. A Tibber Pulse, for example, gives a voltage per phase, as do many solar inverters and smart plugs:

```yaml
sensor:
  - platform: homeassistant
    id: mains_voltage
    entity_id: sensor.voltage_phase1_my_home  # your meter's voltage sensor
  - platform: systemair
    estimated_power:
    estimated_energy:
    power_model:
      voltage: mains_voltage
```

Use the voltage across the unit's supply: phase to neutral on a TN grid (230 V), and the line-to-line voltage of its two phases on an IT grid (common in Norway), which is also about 230 V. Any phase is close enough if you don't know which one. While the voltage is unavailable, or outside 180–260 V, the heater counts at its rated power.

To calibrate with a power meter, run the fans at a steady level with the heater off and adjust `fan_rated_rpm` until the estimate matches. The log shows the values in use and where each came from. Measurements from other models are welcome: the model name, both fan speeds and the measured power.

### `binary_sensor`

Alarms are on while active or acknowledged but still active. "Waiting" reads as off: the rotation guard, for one, sits there for minutes at low rotor speed without a fault.

| key | default name | register | |
|---|---|---|---|
| `fans_running` | Fans running | 1350 |  |
| `alarm_a` | Alarm A | 15900 |  |
| `alarm_b` | Alarm B | 15901 |  |
| `alarm_c` | Alarm C | 15902 |  |
| `supply_fan_control_alarm` | Supply fan control alarm | 15001 |  |
| `extract_fan_control_alarm` | Extract fan control alarm | 15008 |  |
| `frost_protection_alarm` | Frost protection alarm | 15015 |  |
| `defrosting_alarm` | Defrosting alarm | 15022 |  |
| `supply_fan_rpm_alarm` | Supply fan RPM alarm | 15029 |  |
| `extract_fan_rpm_alarm` | Extract fan RPM alarm | 15036 |  |
| `frost_protection_sensor_alarm` | Frost protection sensor alarm | 15057 |  |
| `outdoor_air_sensor_alarm` | Outdoor air sensor alarm | 15064 |  |
| `supply_air_sensor_alarm` | Supply air sensor alarm | 15071 |  |
| `room_air_sensor_alarm` | Room air sensor alarm | 15078 |  |
| `extract_air_sensor_alarm` | Extract air sensor alarm | 15085 |  |
| `extra_controller_sensor_alarm` | Extra controller sensor alarm | 15092 |  |
| `efficiency_sensor_alarm` | Efficiency sensor alarm | 15099 |  |
| `overheat_sensor_alarm` | Overheat sensor alarm | 15106 |  |
| `emergency_thermostat_alarm` | Emergency thermostat alarm | 15113 |  |
| `rotation_guard_alarm` | Rotation guard alarm | 15120 |  |
| `bypass_damper_alarm` | Bypass damper alarm | 15127 |  |
| `secondary_air_alarm` | Secondary air alarm | 15134 |  |
| `filter_alarm` | Filter alarm | 15141 |  |
| `extra_controller_alarm` | Extra controller alarm | 15148 |  |
| `external_stop_alarm` | External stop alarm | 15155 |  |
| `humidity_alarm` | Humidity alarm | 15162 |  |
| `co2_alarm` | CO2 alarm | 15169 |  |
| `low_supply_air_temperature_alarm` | Low supply air temperature alarm | 15176 |  |
| `bypass_feedback_alarm` | Bypass feedback alarm | 15183 |  |
| `manual_override_alarm` | Manual override alarm | 15501 |  |
| `humidity_sensor_alarm` | Humidity sensor alarm | 15508 |  |
| `extract_air_sensor_internal_alarm` | Internal extract air sensor alarm | 15515 |  |
| `manual_fan_stop_alarm` | Manual fan stop alarm | 15522 |  |
| `overheat_temperature_alarm` | Overheat temperature alarm | 15529 |  |
| `fire_alarm` | Fire alarm | 15536 |  |
| `filter_warning` | Filter warning | 15543 |  |

### `select`

Selects take `options:` to relabel their options, in the default order, for example
`options: ["Av", "Lav", "Normal", "Høy"]` on `fan_level`.

| key | default name | register | |
|---|---|---|---|
| `user_mode` | User mode | 1160 | Auto, Manual, Crowded, Refresh, Fireplace, Away, Holiday |
| `fan_level` | Fan level | 1130 | Off, Low, Normal, High |
| `crowded_supply_fan_level` | Crowded supply fan level | 1134 | Normal, High, Maximum |
| `crowded_extract_fan_level` | Crowded extract fan level | 1135 | Normal, High, Maximum |
| `refresh_supply_fan_level` | Refresh supply fan level | 1136 | Normal, High, Maximum |
| `refresh_extract_fan_level` | Refresh extract fan level | 1137 | Normal, High, Maximum |
| `fireplace_supply_fan_level` | Fireplace supply fan level | 1138 | Normal, High, Maximum |
| `fireplace_extract_fan_level` | Fireplace extract fan level | 1139 | Minimum, Low, Normal |
| `away_supply_fan_level` | Away supply fan level | 1140 | Off, Minimum, Low, Normal |
| `away_extract_fan_level` | Away extract fan level | 1141 | Off, Minimum, Low, Normal |
| `holiday_supply_fan_level` | Holiday supply fan level | 1142 | Off, Minimum, Low, Normal |
| `holiday_extract_fan_level` | Holiday extract fan level | 1143 | Off, Minimum, Low, Normal |
| `cooker_hood_supply_fan_level` | Cooker hood supply fan level | 1144 | Minimum, Low, Normal, High, Maximum |
| `cooker_hood_extract_fan_level` | Cooker hood extract fan level | 1145 | Minimum, Low, Normal, High, Maximum |
| `vacuum_cleaner_supply_fan_level` | Vacuum cleaner supply fan level | 1146 | Minimum, Low, Normal, High, Maximum |
| `vacuum_cleaner_extract_fan_level` | Vacuum cleaner extract fan level | 1147 | Minimum, Low, Normal, High, Maximum |
| `digital_input_1_supply_fan_level` | Digital input 1 supply fan level | 1170 | Off, Minimum, Low, Normal, High, Maximum |
| `digital_input_1_extract_fan_level` | Digital input 1 extract fan level | 1171 | Off, Minimum, Low, Normal, High, Maximum |
| `digital_input_2_supply_fan_level` | Digital input 2 supply fan level | 1172 | Off, Minimum, Low, Normal, High, Maximum |
| `digital_input_2_extract_fan_level` | Digital input 2 extract fan level | 1173 | Off, Minimum, Low, Normal, High, Maximum |
| `digital_input_3_supply_fan_level` | Digital input 3 supply fan level | 1174 | Off, Minimum, Low, Normal, High, Maximum |
| `digital_input_3_extract_fan_level` | Digital input 3 extract fan level | 1175 | Off, Minimum, Low, Normal, High, Maximum |
| `pressure_guard_supply_fan_level` | Pressure guard supply fan level | 1176 | Off, Minimum, Low, Normal, High, Maximum |
| `pressure_guard_extract_fan_level` | Pressure guard extract fan level | 1177 | Off, Minimum, Low, Normal, High, Maximum |
| `free_cooling_supply_fan_level` | Free cooling supply fan level | 4111 | Normal, High, Maximum |
| `free_cooling_extract_fan_level` | Free cooling extract fan level | 4112 | Normal, High, Maximum |
| `scheduled_fan_level` | Scheduled fan level | 5059 | Off, Minimum, Low, Normal, High, Maximum, Demand |
| `unscheduled_fan_level` | Unscheduled fan level | 5060 | Off, Minimum, Low, Normal, High, Maximum, Demand |
| `good_air_quality_fan_level` | Good air quality fan level | 1120 | Low, Normal |
| `improving_air_quality_fan_level` | Improving air quality fan level | 1121 | Normal, High, Maximum |
| `temperature_control_mode` | Temperature control mode | 2030 | Supply air, Room, Extract air |
| `airflow_regulation_type` | Airflow regulation type | 1273 | Manual, RPM, Pressure, Flow, External |
| `outdoor_compensation_type` | Outdoor compensation type | 1250 | Supply fan, Supply and extract fans |
| `heater_type` | Heater type | 3001 | None, Electrical, Water, Change-over |
| `bypass_location` | Bypass location | 3002 | Supply, Extract |
| `heat_exchanger_type` | Heat exchanger type | 2132 | Rotating, Plate |
| `cooler_type` | Cooler type | 3013 | None, Water, Change-over |
| `extra_controller_mode` | Extra controller mode | 3014 | None, Preheater, Heating, Cooling, GEO exchanger |
| `preheater_setting` | Preheater setting | 2417 | Auto, Fixed |
| `heater_actuator` | Heater actuator | 13020 | 0-10 V, 2-10 V, 10-0 V, 10-2 V |
| `heat_exchanger_actuator` | Heat exchanger actuator | 13021 | 0-10 V, 2-10 V, 10-0 V, 10-2 V |
| `cooler_actuator` | Cooler actuator | 13022 | 0-10 V, 2-10 V, 10-0 V, 10-2 V |
| `extra_controller_actuator` | Extra controller actuator | 13023 | 0-10 V, 2-10 V, 10-0 V, 10-2 V |
| `change_over_actuator` | Change-over actuator | 13024 | 0-10 V, 2-10 V, 10-0 V, 10-2 V |
| `free_cooling_start_hour` | Free cooling start hour | 4105 | 00, 01, 02, 03, 04, 05, 06, 07, 08, 21, 22, 23 |
| `free_cooling_end_hour` | Free cooling end hour | 4107 | 00, 01, 02, 03, 04, 05, 06, 07, 08, 21, 22, 23 |
| `modbus_baud_rate` | Modbus baud rate | 17001 | 1200, 2400, 4800, 9600, 14400, 19200, 28800, 38400, 57600, 76800, 115200 |
| `modbus_parity` | Modbus parity | 17002 | None, Even, Odd |

Changing `modbus_baud_rate` or `modbus_parity` while connected through the external port cuts the connection until the `uart` settings match. With `auto_configure` on, the next start sets them back.

### `number`

| key | default name | register | |
|---|---|---|---|
| `temperature_setpoint` | Temperature setpoint | 2000 | 12 to 30 °C |
| `filter_period` | Filter period | 7000 | 3 to 15 months |
| `holiday_duration` | Holiday duration | 1100 | 1 to 365 d |
| `away_duration` | Away duration | 1101 | 1 to 72 h |
| `fireplace_duration` | Fireplace duration | 1102 | 1 to 60 min |
| `refresh_duration` | Refresh duration | 1103 | 1 to 240 min |
| `crowded_duration` | Crowded duration | 1104 | 1 to 8 h |
| `holiday_input_off_delay` | Holiday input off delay | 1180 | 0 to 365 d |
| `away_input_off_delay` | Away input off delay | 1181 | 0 to 72 h |
| `fireplace_input_off_delay` | Fireplace input off delay | 1182 | 0 to 60 min |
| `refresh_input_off_delay` | Refresh input off delay | 1183 | 0 to 240 min |
| `crowded_input_off_delay` | Crowded input off delay | 1184 | 0 to 8 h |
| `digital_input_1_off_delay` | Digital input 1 off delay | 1187 | 0 to 240 min |
| `digital_input_2_off_delay` | Digital input 2 off delay | 1188 | 0 to 240 min |
| `digital_input_3_off_delay` | Digital input 3 off delay | 1189 | 0 to 240 min |
| `crowded_temperature_offset` | Crowded temperature offset | 1150 | -10 to 0 °C |
| `eco_heater_offset` | ECO heater offset | 2503 | 0 to 10 °C |
| `scheduled_temperature_offset` | Scheduled temperature offset | 5000 | -10 to 0 °C |
| `unscheduled_temperature_offset` | Unscheduled temperature offset | 5001 | -10 to 0 °C |
| `humidity_demand_p_band` | Humidity demand P-band | 1030 | 1 to 100 % |
| `humidity_demand_i_time` | Humidity demand I-time | 1031 | 0 to 120 s |
| `humidity_demand_setpoint_summer` | Humidity demand setpoint summer | 1032 | 10 to 100 % |
| `humidity_demand_setpoint_winter` | Humidity demand setpoint winter | 1033 | 10 to 100 % |
| `co2_demand_p_band` | CO2 demand P-band | 1040 | 50 to 2000 ppm |
| `co2_demand_i_time` | CO2 demand I-time | 1041 | 0 to 120 s |
| `co2_demand_setpoint` | CO2 demand setpoint | 1042 | 100 to 2000 ppm |
| `fan_regulation_p_band` | Fan regulation P-band | 1270 | 1 to 3000 |
| `fan_regulation_i_time` | Fan regulation I-time | 1271 | 0 to 240 s |
| `winter_compensation_max` | Winter compensation max | 1251 | 0 to 50 % |
| `winter_compensation_max_temperature` | Winter compensation max temperature | 1253 | -30 to 0 °C |
| `winter_compensation_start_temperature` | Winter compensation start temperature | 1255 | -30 to 0 °C |
| `summer_compensation_start_temperature` | Summer compensation start temperature | 1256 | 15 to 30 °C |
| `summer_compensation_max_temperature` | Summer compensation max temperature | 1257 | 15 to 40 °C |
| `summer_compensation_max` | Summer compensation max | 1258 | 0 to 50 % |
| `cascade_p_band` | Cascade P-band | 2010 | 1 to 60 °C |
| `cascade_i_time` | Cascade I-time | 2011 | 0 to 240 s |
| `cascade_min_supply_setpoint` | Cascade min supply setpoint | 2020 | 12 to 40 °C |
| `cascade_max_supply_setpoint` | Cascade max supply setpoint | 2021 | 12 to 40 °C |
| `temperature_control_p_band` | Temperature control P-band | 2040 | 1 to 60 °C |
| `temperature_control_i_time` | Temperature control I-time | 2041 | 0 to 240 s |
| `heater_output_at_0` | Heater output at 0% | 2110 | 0 to 100 % |
| `heater_output_at_100` | Heater output at 100% | 2111 | 0 to 100 % |
| `heater_pump_start_temperature` | Heater pump start temperature | 2112 | 0 to 20 °C |
| `heater_pump_stop_delay` | Heater pump stop delay | 2121 | 0 to 60 min |
| `heat_exchanger_output_at_0` | Heat exchanger output at 0% | 2130 | 0 to 100 % |
| `heat_exchanger_output_at_100` | Heat exchanger output at 100% | 2131 | 0 to 100 % |
| `humidity_transfer_p_band` | Humidity transfer P-band | 2200 | 0.1 to 4 g/kg |
| `humidity_transfer_i_time` | Humidity transfer I-time | 2201 | 0 to 120 s |
| `humidity_transfer_setpoint` | Humidity transfer setpoint | 2202 | 45 to 100 % |
| `cooler_output_at_0` | Cooler output at 0% | 2300 | 0 to 100 % |
| `cooler_output_at_100` | Cooler output at 100% | 2301 | 0 to 100 % |
| `cooling_limit` | Cooling limit | 2314 | 0 to 10 °C |
| `cooler_outdoor_interlock` | Cooler outdoor air interlock | 2315 | 0 to 20 °C |
| `cooler_pump_stop_delay` | Cooler pump stop delay | 2316 | 0 to 60 min |
| `extra_controller_p_band` | Extra controller P-band | 2400 | 1 to 60 °C |
| `extra_controller_i_time` | Extra controller I-time | 2401 | 0 to 240 s |
| `extra_controller_setpoint` | Extra controller setpoint | 2402 | -30 to 40 °C |
| `extra_controller_pump_start_temperature` | Extra controller pump start temperature | 2403 | 0 to 20 °C |
| `extra_controller_pump_stop_delay` | Extra controller pump stop delay | 2404 | 0 to 60 min |
| `geo_preheater_setpoint` | GEO preheater setpoint | 2419 | -30 to 10 °C |
| `geo_preheater_activation_temperature` | GEO preheater activation temperature | 2420 | -30 to 0 °C |
| `geo_precooler_setpoint` | GEO precooler setpoint | 2421 | 10 to 30 °C |
| `geo_precooler_activation_temperature` | GEO precooler activation temperature | 2422 | 15 to 30 °C |
| `change_over_pump_start_temperature` | Change-over pump start temperature | 2450 | 0 to 20 °C |
| `change_over_pump_stop_delay` | Change-over pump stop delay | 2451 | 0 to 60 min |
| `free_cooling_outdoor_high_limit` | Free cooling outdoor high limit | 4102 | 7 to 30 °C |
| `free_cooling_outdoor_low_limit` | Free cooling outdoor low limit | 4103 | 7 to 30 °C |
| `free_cooling_room_cancel_temperature` | Free cooling room cancel temperature | 4104 | 12 to 30 °C |
| `free_cooling_start_minute` | Free cooling start minute | 4106 | 0 to 59 min |
| `free_cooling_end_minute` | Free cooling end minute | 4108 | 0 to 59 min |
| `supply_fan_k_factor` | Supply fan K-factor | 14400 | 0 to 1000 |
| `extract_fan_k_factor` | Extract fan K-factor | 14401 | 0 to 1000 |
| `supply_pressure_at_0v` | Supply pressure at 0 V | 12700 | 0 to 500 Pa |
| `supply_pressure_at_10v` | Supply pressure at 10 V | 12701 | 0 to 2500 Pa |
| `extract_pressure_at_0v` | Extract pressure at 0 V | 12800 | 0 to 500 Pa |
| `extract_pressure_at_10v` | Extract pressure at 10 V | 12801 | 0 to 2500 Pa |
| `supply_flow_alarm_limit` | Supply flow alarm limit | 12601 | 0 to 100 % |
| `supply_pressure_alarm_limit` | Supply pressure alarm limit | 12602 | 0 to 50 Pa |
| `extract_flow_alarm_limit` | Extract flow alarm limit | 12603 | 0 to 100 % |
| `extract_pressure_alarm_limit` | Extract pressure alarm limit | 12604 | 0 to 50 Pa |

### `button`

| key | default name | register | what it does |
|---|---|---|---|
| `filter_reset` | Filter changed | 7000 | Writes the filter period back unchanged, which restarts the filter timer and clears the filter warning. Press it after changing the filters. |

### `switch`

| key | default name | register | |
|---|---|---|---|
| `eco_mode` | ECO mode | 2504 |  |
| `free_cooling` | Free cooling | 4100 |  |
| `humidity_demand_control` | Humidity demand control | 1034 |  |
| `co2_demand_control` | CO2 demand control | 1043 |  |
| `cooling_recovery` | Cooling recovery | 2133 |  |
| `humidity_transfer_control` | Humidity transfer control | 2203 |  |
| `passive_house` | Passive house | 2262 |  |
| `manual_fan_stop_allowed` | Manual fan stop allowed | 1352 |  |
| `automatic_daylight_saving` | Automatic daylight saving time | 6006 |  |
