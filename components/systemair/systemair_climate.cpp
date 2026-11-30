#include "systemair_climate.h"

#ifdef USE_CLIMATE

#include <cmath>

#include "esphome/core/log.h"

namespace esphome::systemair {

static const char *const TAG = "systemair.climate";

// User modes by register value. Away maps to Home Assistant's standard preset (translated by Home Assistant);
// the others are custom presets. nullptr: no preset (Away is handled separately).
static constexpr const char *USER_MODES[] = {"Auto", "Manual", "Crowded", "Refresh", "Fireplace", nullptr, "Holiday"};
static constexpr uint16_t USER_MODE_AWAY = 5;

void SystemairClimate::setup() {
  this->set_supported_custom_presets({"Auto", "Manual", "Crowded", "Refresh", "Fireplace", "Holiday"});
  // Offer Auto only while the unit can hold it. Home Assistant reads the presets when it connects, so a change
  // shows after a reconnect; the hub refuses Auto meanwhile.
  this->hub_->track_auto_conditions();
  this->hub_->add_on_auto_allowed_callback([this](bool allowed) {
    if (allowed) {
      this->set_supported_custom_presets({"Auto", "Manual", "Crowded", "Refresh", "Fireplace", "Holiday"});
    } else {
      this->set_supported_custom_presets({"Manual", "Crowded", "Refresh", "Fireplace", "Holiday"});
    }
  });
  this->mode = climate::CLIMATE_MODE_FAN_ONLY;
  // The hub polls these with the other entities.
  this->hub_->add_item(new SystemairCallbackItem(REG_FAN_LEVEL, VALUE_U16, [this](int32_t v) {
    this->on_fan_level_(v);
    this->publish_state();
  }));
  this->hub_->add_item(new SystemairCallbackItem(REG_USER_MODE, VALUE_U16, [this](int32_t v) {
    this->on_user_mode_(v);
    this->publish_state();
  }));
  this->hub_->add_item(new SystemairCallbackItem(REG_MANUAL_FAN_STOP_ALLOWED, VALUE_U16,
                                                 [this](int32_t v) { this->fan_stop_allowed_ = v & 1; }));
  this->hub_->add_item(new SystemairCallbackItem(REG_TEMPERATURE_SETPOINT, VALUE_S16, [this](int32_t v) {
    this->target_temperature = v / 10.0f;
    this->publish_state();
  }));
  this->hub_->add_item(new SystemairCallbackItem(this->current_temperature_register_, VALUE_S16, [this](int32_t v) {
    this->current_temperature = v / 10.0f;
    this->publish_state();
  }));
}

climate::ClimateTraits SystemairClimate::traits() {
  climate::ClimateTraits traits;
  traits.add_feature_flags(climate::CLIMATE_SUPPORTS_CURRENT_TEMPERATURE);
  traits.set_supported_modes({climate::CLIMATE_MODE_FAN_ONLY});
  // The unit silently drops fan level 0 unless manual fan stop is allowed. Home Assistant reads these traits when it
  // connects, so a later change of that setting shows after a reconnect; calls are checked against the current value.
  if (this->fan_stop_allowed_ == 0) {
    traits.set_supported_fan_modes({climate::CLIMATE_FAN_LOW, climate::CLIMATE_FAN_MEDIUM, climate::CLIMATE_FAN_HIGH});
  } else {
    traits.set_supported_fan_modes(
        {climate::CLIMATE_FAN_OFF, climate::CLIMATE_FAN_LOW, climate::CLIMATE_FAN_MEDIUM, climate::CLIMATE_FAN_HIGH});
  }
  traits.set_supported_presets({climate::CLIMATE_PRESET_AWAY});
  traits.set_visual_min_temperature(12);
  traits.set_visual_max_temperature(30);
  traits.set_visual_target_temperature_step(1);
  traits.set_visual_current_temperature_step(0.1);
  return traits;
}

void SystemairClimate::on_fan_level_(int32_t level) {
  switch (level) {
    case 0:
      this->fan_mode = climate::CLIMATE_FAN_OFF;
      break;
    case 2:
      this->fan_mode = climate::CLIMATE_FAN_LOW;
      break;
    case 3:
      this->fan_mode = climate::CLIMATE_FAN_MEDIUM;
      break;
    case 4:
      this->fan_mode = climate::CLIMATE_FAN_HIGH;
      break;
    default:
      this->fan_mode.reset();
  }
}

void SystemairClimate::on_user_mode_(int32_t mode) {
  this->user_mode_ = mode;
  if (mode == USER_MODE_AWAY) {
    this->clear_custom_preset_();
    this->preset = climate::CLIMATE_PRESET_AWAY;
  } else if (mode >= 0 && size_t(mode) < sizeof(USER_MODES) / sizeof(USER_MODES[0])) {
    this->preset.reset();
    this->set_custom_preset_(USER_MODES[mode]);
  } else {
    // 7-12 are started by inputs (cooker hood, vacuum cleaner, digital inputs 1-3, pressure guard) and can't be
    // requested over Modbus, so they have no preset here.
    this->preset.reset();
    this->clear_custom_preset_();
  }
}

void SystemairClimate::control(const climate::ClimateCall &call) {
  if (call.get_target_temperature().has_value()) {
    // The unit ignores setpoints outside 12-30 °C, and a service call can skip the frontend's limits.
    const float target = clamp(*call.get_target_temperature(), 12.0f, 30.0f);
    this->hub_->write_register(REG_TEMPERATURE_SETPOINT, uint16_t(lroundf(target * 10)));
    this->target_temperature = target;
  }
  if (call.get_fan_mode().has_value()) {
    uint16_t level;
    switch (*call.get_fan_mode()) {
      case climate::CLIMATE_FAN_OFF:
        level = 0;
        break;
      case climate::CLIMATE_FAN_LOW:
        level = 2;
        break;
      case climate::CLIMATE_FAN_HIGH:
        level = 4;
        break;
      default:
        level = 3;
    }
    this->hub_->write_register(REG_FAN_LEVEL, level);
    this->fan_mode = *call.get_fan_mode();
    // The unit only runs at this level in Manual mode, so switch to it unless this call also picks a preset.
    if (this->user_mode_ != USER_MODE_MANUAL && !call.get_preset().has_value() && !call.has_custom_preset())
      this->set_user_mode_(USER_MODE_MANUAL);
  }
  if (call.get_preset().has_value() && *call.get_preset() == climate::CLIMATE_PRESET_AWAY) {
    this->set_user_mode_(USER_MODE_AWAY);
  } else if (call.has_custom_preset()) {
    const auto preset = call.get_custom_preset();
    for (uint16_t mode = 0; mode < sizeof(USER_MODES) / sizeof(USER_MODES[0]); mode++) {
      if (USER_MODES[mode] != nullptr && preset == USER_MODES[mode])
        this->set_user_mode_(mode);
    }
  }
  this->publish_state();
}

void SystemairClimate::set_user_mode_(uint16_t mode) {
  this->hub_->write_register(REG_USER_MODE_CHANGE_REQUEST, mode + 1);
}

void SystemairClimate::dump_config() {
  LOG_CLIMATE("", "Systemair climate", this);
  ESP_LOGCONFIG(TAG, "  Current temperature register: %u", this->current_temperature_register_);
}

}  // namespace esphome::systemair

#endif  // USE_CLIMATE
