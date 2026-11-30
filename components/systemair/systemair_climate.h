#pragma once

#include "esphome/core/defines.h"

#ifdef USE_CLIMATE

#include "esphome/components/climate/climate.h"
#include "esphome/core/component.h"
#include "systemair.h"

namespace esphome::systemair {

// Manual-mode fan level: 0 off, 2 low, 3 normal, 4 high. The unit only runs at it in Manual mode; other values are
// ignored, and 0 only sticks if manual fan stop is allowed in the unit's settings.
static constexpr uint16_t REG_FAN_LEVEL = 1130;
static constexpr uint16_t REG_USER_MODE = 1160;               // active user mode, 0-12
static constexpr uint16_t USER_MODE_MANUAL = 1;
static constexpr uint16_t REG_TEMPERATURE_SETPOINT = 2000;    // 0.1 °C
static constexpr uint16_t REG_MANUAL_FAN_STOP_ALLOWED = 1352;  // bit 0: fan level 0 is accepted

/// Thermostat view of the unit: temperature setpoint, fan level as fan modes, user modes as presets.
class SystemairClimate : public climate::Climate, public Component {
 public:
  void setup() override;
  void dump_config() override;
  void set_hub(Systemair *hub) { this->hub_ = hub; }
  void set_current_temperature_register(uint16_t reg) { this->current_temperature_register_ = reg; }

 protected:
  climate::ClimateTraits traits() override;
  void control(const climate::ClimateCall &call) override;
  void set_user_mode_(uint16_t mode);
  void on_fan_level_(int32_t level);
  void on_user_mode_(int32_t mode);

  Systemair *hub_{nullptr};
  uint16_t current_temperature_register_{12102};
  int32_t user_mode_{-1};
  int32_t fan_stop_allowed_{-1};
};

}  // namespace esphome::systemair

#endif  // USE_CLIMATE
