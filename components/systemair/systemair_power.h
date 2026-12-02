#pragma once

#include "systemair.h"

#ifdef USE_SENSOR
#include <array>
#include <cmath>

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
  void set_energy_sensor(sensor::Sensor *sensor) { this->energy_sensor_ = sensor; }
  // Overrides of the model table; NAN = not set.
  void set_base_power(float w) { this->base_override_ = w; }
  void set_fan_rated_power(float w) { this->fan_override_ = w; }
  void set_fan_rated_rpm(float rpm) { this->rpm_override_ = rpm; }
  void set_heater_power(float w) { this->heater_override_ = w; }
  void set_heater_duty_scale(float scale) { this->scale_override_ = scale; }
  void set_heater_active_power(float w) { this->active_override_ = w; }
  void set_heater_hold(uint32_t ms) { this->hold_override_ = ms / 1000.0f; }
  float get_setup_priority() const override { return setup_priority::DATA; }

  void setup() override {
    // Supply and extract fan speed, supply and extract fan output, heater triac output, heater type.
    static constexpr std::array<uint16_t, 6> REGS = {12400, 12401, 14000, 14001, 2148, 3001};
    for (size_t i = 0; i < REGS.size(); i++)
      this->hub_->add_item(new SystemairCallbackItem(REGS[i], VALUE_U16, [this, i](int32_t v) { this->in_[i] = v; }));
    this->rpm_pref_ = global_preferences->make_preference<std::array<uint16_t, 2>>(fnv1_hash("systemair_fan_rpm"));
    this->rpm_pref_.load(&this->calibrated_rpm_);
    if (this->energy_sensor_ != nullptr) {
      this->energy_pref_ = global_preferences->make_preference<double>(this->energy_sensor_->get_preference_hash());
      this->energy_pref_.load(&this->energy_wh_);
      this->energy_sensor_->publish_state(this->rounded_energy_());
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
                  "  Heater on-time: %.2f x triac output (%s)\n"
                  "  Heater stage: +%.0f W while active (%s), held %.0f s after demand stops (%s)",
                  this->model_.c_str(), this->row_->family, this->row_->size, this->row_->variant ? " " : "",
                  this->row_->variant ? this->row_->variant : "", this->row_->source, this->base_w_(),
                  source(this->base_override_), this->fan_w_(), source(this->fan_override_),
                  (unsigned) this->rated_rpm_(0), (unsigned) this->rated_rpm_(1), this->rpm_source_(),
                  this->heater_w_(), this->heater_source_(), this->heater_scale_(), source(this->scale_override_),
                  this->heater_active_w_(), source(this->active_override_), this->heater_hold_s_(),
                  source(this->hold_override_));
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
  float heater_active_w_() const {
    return std::isnan(this->active_override_) ? this->row_->heater_active_w : this->active_override_;
  }
  float heater_hold_s_() const {
    return std::isnan(this->hold_override_) ? this->row_->heater_hold_s : this->hold_override_;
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
    if (this->in_[4] > 0)
      this->heater_active_at_ = now;
    const uint32_t since = this->heater_active_at_ == 0 ? UINT32_MAX : now - this->heater_active_at_;
    float w = this->base_w_() + heater_power(this->heater_w_(), this->in_[4], this->heater_scale_(),
                                             this->heater_active_w_(), since, this->heater_hold_s_());
    for (int fan = 0; fan < 2; fan++)
      w += fan_power(this->fan_w_(), this->rated_rpm_(fan), this->in_[fan], this->in_[2 + fan]);
    // Each interval counts at the power found at its start; the values only change at polls.
    if (this->counted_at_ != 0)
      this->energy_wh_ += double(this->power_w_) * (now - this->counted_at_) / 3600000.0;
    this->counted_at_ = now;
    this->power_w_ = w;

    if (this->power_sensor_ != nullptr && this->power_sensor_->state != std::round(w))
      this->power_sensor_->publish_state(std::round(w));
    if (this->energy_sensor_ != nullptr) {
      const float kwh = this->rounded_energy_();
      if (this->energy_sensor_->state != kwh)
        this->energy_sensor_->publish_state(kwh);
      if (now - this->saved_at_ >= SAVE_INTERVAL_MS)
        this->save_energy_();
    }
  }

  float rounded_energy_() const { return std::round(this->energy_wh_) / 1000.0f; }  // kWh, to the Wh
  void save_energy_() {
    if (this->energy_sensor_ == nullptr)
      return;
    this->energy_pref_.save(&this->energy_wh_);
    this->saved_at_ = millis();
  }

  Systemair *hub_;
  sensor::Sensor *power_sensor_{nullptr};
  sensor::Sensor *energy_sensor_{nullptr};
  float base_override_{NAN}, fan_override_{NAN}, rpm_override_{NAN}, heater_override_{NAN};
  float scale_override_{NAN}, active_override_{NAN}, hold_override_{NAN};
  uint32_t heater_active_at_{0};  // when the triac output was last above 0
  const PowerModel *row_{&POWER_MODEL_FALLBACK};
  bool selected_{false};
  std::string model_;
  std::array<int32_t, 6> in_{-1, -1, -1, -1, -1, -1};
  std::array<uint16_t, 2> calibrated_rpm_{0, 0};
  std::array<uint32_t, 2> full_since_{0, 0};
  ESPPreferenceObject rpm_pref_, energy_pref_;
  double energy_wh_{0};
  float power_w_{0};
  uint32_t counted_at_{0}, saved_at_{0};
};

}  // namespace esphome::systemair
#endif  // USE_SENSOR
