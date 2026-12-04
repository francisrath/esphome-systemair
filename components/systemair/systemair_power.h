#pragma once

#include "systemair.h"

#ifdef USE_SENSOR
#include <array>
#include <cmath>
#include <cstdio>
#include <string>

#include "esphome/components/sensor/sensor.h"
#include "esphome/core/component.h"
#include "esphome/core/hal.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"
#include "esphome/core/preferences.h"
#include "power_model.h"

namespace esphome::systemair {

/// Estimated power and energy of the unit, from the fan speeds and the heater output. See power_model.h.
class SystemairPower : public Component {
 public:
  explicit SystemairPower(Systemair *hub) : hub_(hub) {}
  void set_power_sensor(sensor::Sensor *sensor) { this->power_sensor_ = sensor; }
  // 0 total, 1 heater, 2 fans and base.
  void set_energy_sensor(size_t i, sensor::Sensor *sensor) { this->energy_[i].sensor = sensor; }
  // Overrides of the model table; NAN = not set.
  void set_base_power(float w) { this->base_override_ = w; }
  void set_fan_rated_power(float w) { this->fan_override_ = w; }
  void set_fan_rated_rpm(float rpm) { this->rpm_override_ = rpm; }
  void set_heater_power(float w) { this->heater_override_ = w; }
  void set_heater_duty_scale(float scale) { this->scale_override_ = scale; }
  void set_voltage_sensor(sensor::Sensor *sensor) { this->voltage_ = sensor; }
  float get_setup_priority() const override { return setup_priority::DATA; }

  void setup() override {
    // Supply and extract fan speed, supply and extract fan output, heater triac output, heater type, clock seconds.
    static constexpr std::array<uint16_t, 7> REGS = {12400, 12401, 14000, 14001, 2148, 3001, 6005};
    for (size_t i = 0; i < REGS.size(); i++)
      this->hub_->add_item(new SystemairCallbackItem(REGS[i], VALUE_U16, [this, i](int32_t v) { this->in_[i] = v; }));
    this->rpm_pref_ = global_preferences->make_preference<std::array<uint16_t, 2>>(fnv1_hash("systemair_fan_rpm"));
    this->rpm_pref_.load(&this->calibrated_rpm_);
    for (auto &e : this->energy_) {
      if (e.sensor == nullptr)
        continue;
      e.pref = global_preferences->make_preference<double>(e.sensor->get_preference_hash());
      e.pref.load(&e.wh);
      e.sensor->publish_state(e.kwh());
    }
    this->set_interval("power", this->hub_->get_update_interval(), [this]() { this->tick_(); });
  }

  void on_shutdown() override { this->save_energy_(); }

  void dump_config() override {
    ESP_LOGCONFIG(TAG, "Systemair power estimate:");
    if (!this->selected_) {
      ESP_LOGCONFIG(TAG, "  Waiting for the unit model");
      return;
    }
    ESP_LOGCONFIG(TAG,
                  "  Model: '%s', table row %s %u%s%s (source %c)\n"
                  "  Base power: %.0f W (%s)\n"
                  "  Fan rated power: %.0f W per fan (%s)\n"
                  "  Fan rated speed: %u / %u rpm (%s)\n"
                  "  Heater power: %.0f W (%s)\n"
                  "  Heater on-time: %s\n"
                  "  Mains voltage: %s",
                  this->model_.c_str(), this->row_->family, this->row_->size, this->row_->variant ? " " : "",
                  this->row_->variant ? this->row_->variant : "", this->row_->source, this->base_w_(),
                  source(this->base_override_), this->fan_w_(), source(this->fan_override_),
                  (unsigned) this->rated_rpm_(0), (unsigned) this->rated_rpm_(1), this->rpm_source_(),
                  this->heater_w_(), this->heater_source_(), this->duty_source_().c_str(),
                  this->voltage_ == nullptr ? "230 V (heater as rated)" : "from sensor, heater scaled from 230 V");
  }

 protected:
  static constexpr const char *TAG = "systemair.power";
  static constexpr uint32_t SAVE_INTERVAL_MS = 10 * 60 * 1000;
  static constexpr uint32_t CALIBRATE_AFTER_MS = 30000;  // full output this long before a speed counts as rated

  static const char *source(float override) { return std::isnan(override) ? "model table" : "yaml"; }
  float base_w_() const { return std::isnan(this->base_override_) ? this->row_->base_w : this->base_override_; }
  float heater_scale_() const {
    return std::isnan(this->scale_override_) ? this->row_->heater_scale : this->scale_override_;
  }
  bool clock_() const { return this->in_[6] >= 0 && this->in_[6] < 60; }
  std::string duty_source_() const {
    if (this->clock_())
      return "triac output at each pulse start (clock seconds)";
    char buf[64];
    snprintf(buf, sizeof(buf), "%.2f x average triac output (%s)", this->heater_scale_(),
             source(this->scale_override_));
    return buf;
  }
  float fan_w_() const { return std::isnan(this->fan_override_) ? this->row_->fan_w : this->fan_override_; }
  // 0 while unknown: then fan power comes from the output %.
  float rated_rpm_(int fan) const {
    if (!std::isnan(this->rpm_override_))
      return this->rpm_override_;
    return this->row_->fan_rpm > 0 ? this->row_->fan_rpm : this->calibrated_rpm_[fan];
  }
  const char *rpm_source_() const {
    if (!std::isnan(this->rpm_override_))
      return "yaml";
    if (this->row_->fan_rpm > 0)
      return "model table";
    return this->calibrated_rpm_[0] > 0 && this->calibrated_rpm_[1] > 0 ? "calibrated at full output"
                                                                         : "not calibrated: estimating from output %";
  }
  // The unit's heater type (3001: 1 electrical) overrides the table: a water coil or no heater draws nothing.
  float heater_w_() const {
    if (!std::isnan(this->heater_override_))
      return this->heater_override_;
    return this->in_[5] >= 0 && this->in_[5] != 1 ? 0 : this->row_->heater_w;
  }
  const char *heater_source_() const {
    if (!std::isnan(this->heater_override_))
      return "yaml";
    return this->in_[5] >= 0 && this->in_[5] != 1 ? "unit has no electric heater" : "model table";
  }

  void select_model_() {
    this->model_ = this->hub_->get_model();
    std::string unknown;
    this->row_ = &find_power_model(this->model_, &unknown);
    this->selected_ = true;
    if (this->row_ == &POWER_MODEL_FALLBACK) {
      ESP_LOGW(TAG, "Unknown model '%s': using generic values, set power_model in yaml (and please report it)",
               this->model_.c_str());
    } else if (!unknown.empty()) {
      ESP_LOGW(TAG, "Unknown variant '%s' in '%s', using %s %u", unknown.c_str(), this->model_.c_str(),
               this->row_->family, this->row_->size);
    }
    this->dump_config();
  }

  void calibrate_(uint32_t now) {
    for (int fan = 0; fan < 2; fan++) {
      if (this->in_[2 + fan] < 98) {
        this->full_since_[fan] = 0;
      } else if (this->full_since_[fan] == 0) {
        this->full_since_[fan] = now;
      } else if (now - this->full_since_[fan] >= CALIBRATE_AFTER_MS && this->in_[fan] > this->calibrated_rpm_[fan]) {
        this->calibrated_rpm_[fan] = this->in_[fan];
        this->rpm_pref_.save(&this->calibrated_rpm_);
        ESP_LOGI(TAG, "%s fan: %u rpm at full output", fan == 0 ? "Supply" : "Extract", this->calibrated_rpm_[fan]);
      }
    }
  }

  void tick_() {
    if (this->hub_->is_checking())
      return;
    if (!this->selected_ || this->hub_->get_model() != this->model_)
      this->select_model_();
    const uint32_t now = millis();
    bool known = this->hub_->is_responding();
    for (size_t i = 0; i < 5; i++)
      known &= this->in_[i] >= 0;
    if (!known) {
      // No current values: power unknown, and no energy counted until they come back.
      this->counted_at_ = 0;
      if (this->power_sensor_ != nullptr && !std::isnan(this->power_sensor_->state))
        this->power_sensor_->publish_state(NAN);
      return;
    }
    this->calibrate_(now);
    const float heater_w =
        heater_at_voltage(this->heater_w_(), this->voltage_ == nullptr ? NAN : this->voltage_->get_state());
    // With the unit's clock the on-time is known from the triac output at the pulse start; without it, scale the average.
    const float heater = this->clock_() ? heater_power(heater_w, this->cycle_.update(now, this->in_[6], this->in_[4]), 1)
                                        : heater_power(heater_w, this->in_[4], this->heater_scale_());
    float fans = this->base_w_();
    for (int fan = 0; fan < 2; fan++)
      fans += fan_power(this->fan_w_(), this->rated_rpm_(fan), this->in_[fan], this->in_[2 + fan]);
    const float w = heater + fans;
    // Each interval counts at the power found at its start; the values only change at polls.
    if (this->counted_at_ != 0) {
      const double hours = (now - this->counted_at_) / 3600000.0;
      for (size_t i = 0; i < 3; i++)
        this->energy_[i].wh += this->power_w_[i] * hours;
    }
    this->counted_at_ = now;
    this->power_w_ = {w, heater, fans};

    if (this->power_sensor_ != nullptr && this->power_sensor_->state != std::round(w))
      this->power_sensor_->publish_state(std::round(w));
    for (auto &e : this->energy_) {
      if (e.sensor != nullptr && e.sensor->state != e.kwh())
        e.sensor->publish_state(e.kwh());
    }
    if (now - this->saved_at_ >= SAVE_INTERVAL_MS)
      this->save_energy_();
  }

  void save_energy_() {
    for (auto &e : this->energy_) {
      if (e.sensor != nullptr)
        e.pref.save(&e.wh);
    }
    this->saved_at_ = millis();
  }

  Systemair *hub_;
  sensor::Sensor *power_sensor_{nullptr};
  float base_override_{NAN}, fan_override_{NAN}, rpm_override_{NAN}, heater_override_{NAN};
  float scale_override_{NAN};
  const PowerModel *row_{&POWER_MODEL_FALLBACK};
  bool selected_{false};
  std::string model_;
  std::array<int32_t, 7> in_{-1, -1, -1, -1, -1, -1, -1};
  HeaterCycle cycle_;
  sensor::Sensor *voltage_{nullptr};
  std::array<uint16_t, 2> calibrated_rpm_{0, 0};
  std::array<uint32_t, 2> full_since_{0, 0};
  ESPPreferenceObject rpm_pref_;
  struct Energy {
    float kwh() const { return std::round(this->wh) / 1000.0f; }  // to the Wh
    sensor::Sensor *sensor{nullptr};
    ESPPreferenceObject pref;
    double wh{0};
  };
  std::array<Energy, 3> energy_;     // total, heater, fans and base
  std::array<float, 3> power_w_{};  // the same parts, at the last poll
  uint32_t counted_at_{0}, saved_at_{0};
};

}  // namespace esphome::systemair
#endif  // USE_SENSOR
