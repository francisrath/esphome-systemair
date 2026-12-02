#pragma once

#include <cmath>
#include <vector>

#include "esphome/core/log.h"
#include "systemair.h"

#ifdef USE_SENSOR
#include "esphome/components/sensor/sensor.h"
#endif
#ifdef USE_BINARY_SENSOR
#include "esphome/components/binary_sensor/binary_sensor.h"
#endif
#ifdef USE_NUMBER
#include "esphome/components/number/number.h"
#endif
#ifdef USE_SELECT
#include "esphome/components/select/select.h"
#endif
#ifdef USE_SWITCH
#include "esphome/components/switch/switch.h"
#endif
#ifdef USE_BUTTON
#include "esphome/components/button/button.h"
#endif

namespace esphome::systemair {

#ifdef USE_SENSOR
class SystemairSensor : public sensor::Sensor, public SystemairItem {
 public:
  SystemairSensor(uint16_t address, ValueType type, float scale) : SystemairItem(address, type), scale_(scale) {}
  void on_value(int32_t raw) override {
    float value = raw * this->scale_;
    // Round to the entity's accuracy before publishing, and skip unchanged values. Registers
    // like the filter timer (seconds, shown in days) otherwise publish a new fractional value
    // on every poll and flood the Home Assistant recorder with meaningless changes.
    int8_t decimals = this->get_accuracy_decimals();
    if (decimals >= 0) {
      float factor = std::pow(10.0f, decimals);
      value = std::round(value * factor) / factor;
    }
    if (this->has_state() && value == this->get_raw_state())
      return;
    this->publish_state(value);
  }

 protected:
  float scale_;
};
#endif

#ifdef USE_BINARY_SENSOR
class SystemairBinarySensor : public binary_sensor::BinarySensor, public SystemairItem {
 public:
  SystemairBinarySensor(uint16_t address, uint16_t mask) : SystemairItem(address, VALUE_U16), mask_(mask) {}
  void on_value(int32_t raw) override { this->publish_state((raw & this->mask_) != 0); }

 protected:
  uint16_t mask_;
};
#endif

#ifdef USE_NUMBER
class SystemairNumber : public number::Number, public SystemairItem {
 public:
  SystemairNumber(Systemair *hub, uint16_t address, ValueType type, float scale)
      : SystemairItem(address, type), hub_(hub), scale_(scale) {}
  void on_value(int32_t raw) override { this->publish_state(raw * this->scale_); }

 protected:
  void control(float value) override {
    this->hub_->write_register(this->address_, uint16_t(int16_t(lroundf(value / this->scale_))));
    this->publish_state(value);
  }
  Systemair *hub_;
  float scale_;
};
#endif

#ifdef USE_SELECT
class SystemairSelect : public select::Select, public SystemairItem {
 public:
  /// write_address/write_offset: user mode is read from one register and changed through another, as mode + 1.
  SystemairSelect(Systemair *hub, uint16_t address, std::vector<uint16_t> values, uint16_t write_address,
                  int16_t write_offset)
      : SystemairItem(address, VALUE_U16),
        hub_(hub),
        values_(std::move(values)),
        write_address_(write_address),
        write_offset_(write_offset) {}
  void on_value(int32_t raw) override {
    for (size_t i = 0; i < this->values_.size(); i++) {
      if (this->values_[i] == raw) {
        this->publish_state(i);
        return;
      }
    }
  }

 protected:
  void control(size_t index) override {
    this->hub_->write_register(this->write_address_, this->values_[index] + this->write_offset_);
    this->publish_state(index);
  }
  Systemair *hub_;
  std::vector<uint16_t> values_;
  uint16_t write_address_;
  int16_t write_offset_;
};
#endif

#ifdef USE_SWITCH
class SystemairSwitch : public switch_::Switch, public SystemairItem {
 public:
  SystemairSwitch(Systemair *hub, uint16_t address) : SystemairItem(address, VALUE_U16), hub_(hub) {}
  void on_value(int32_t raw) override { this->publish_state((raw & 1) != 0); }

 protected:
  void write_state(bool state) override {
    this->hub_->write_register(this->address_, state ? 1 : 0);
    this->publish_state(state);
  }
  Systemair *hub_;
};
#endif

#ifdef USE_BUTTON
/// Filter changed: writing the filter period (7000), even unchanged, restarts the filter timer and clears the filter
/// warning. The button follows the period so it can write it back as is.
class SystemairFilterResetButton : public button::Button, public SystemairItem {
 public:
  explicit SystemairFilterResetButton(Systemair *hub) : SystemairItem(REG_FILTER_PERIOD, VALUE_U16), hub_(hub) {}
  void on_value(int32_t raw) override { this->period_ = raw; }

 protected:
  static constexpr uint16_t REG_FILTER_PERIOD = 7000;  // months
  void press_action() override {
    if (this->period_ < 0) {
      ESP_LOGW("systemair", "Filter period not read yet; filter not reset");
      return;
    }
    ESP_LOGI("systemair", "Filter changed: restarting the filter timer (%d months)", (int) this->period_);
    this->hub_->write_register(REG_FILTER_PERIOD, this->period_, true);  // the write is the reset
  }
  Systemair *hub_;
  int32_t period_{-1};
};
#endif

}  // namespace esphome::systemair
