#pragma once
// Estimated electrical power of a SAVE unit, from fan speeds and heater output. Plain C++, so it can be tested on
// the host: c++ -std=c++17 -I components tests/power_model_test.cpp && ./a.out
//
// P = base + fan_w * ((rpm_supply / rated_rpm)^3 + (rpm_extract / rated_rpm)^3) + heater_w * heater% / 100
//
// Fan power follows the cube of the fan speed (not of the output %). Measured on a VSR 500 with a power meter
// (2026-12-02): within 2.5 % from 2100 to 4080 rpm. The after-heater switches full power on and off with a period of
// about 60 s, so the heater term is an average over a minute or more.
//
// Fan power (P1 max per fan) and heater power per model come from Systemair's data sheets:
//   https://a.storyblok.com/f/108972/x/023e734455/save_b2b_product_range_technical_leaflet.pdf
//   https://a.storyblok.com/f/108972/x/5b9fa92f00/save-b2b-product-range-and-technical-specifications.pdf
// and the VSR 400, VSR 200/B, VTR 150/B and VTC 200 installation manuals.

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace esphome::systemair {

/// The heater runs as slow PWM: each minute of the unit's clock (seconds in register 6005) it switches on at second 0
/// and stays on while the second is below 0.6 x the triac output (2148) (firmware v1.24.0, and measured against a power
/// meter on a VSR 500, 2026-12-02). So the on-time is set by 2148 at the pulse start, and the duty is that value %.
/// But 2148 swings within each minute: it peaks at the pulse start and drops once the heated air reaches the sensor.
/// Without the clock, the estimate has only the average, which needed about 1.2 against the meter (1.23 at 18 %, 1.04
/// at 2-5 %).
static constexpr float HEATER_DUTY_SCALE = 1.2f;

struct PowerModel {
  const char *family;   // VTR, VSR, VTC, VSC
  uint16_t size;
  const char *variant;  // nullptr: the base row; otherwise a token that must be in the model name
  float base_w;         // controller, one simple panel, one ESP32/RS-485 board
  float fan_w;          // per fan, P1 max
  uint16_t fan_rpm;     // at full output; 0 = unknown
  float heater_w;       // electric after-heater; 0 = none as standard (a water coil or an accessory)
  char source;          // M measured, O official data sheet, T third party, C sources disagree
  float heater_scale = HEATER_DUTY_SCALE;  // heater on-time / average triac output (2148)
};

static const PowerModel POWER_MODELS[] = {
    {"VTR", 100, nullptr, 13, 35, 0, 0, 'O'},  // 250 W heater as accessory
    {"VTR", 150, nullptr, 13, 86, 0, 500, 'O'},  // 500/1000 W variants; the leaflet says 81 W fans
    {"VTR", 200, nullptr, 13, 86, 0, 500, 'T'},
    {"VTR", 250, nullptr, 13, 81, 0, 500, 'O'},  // 500/1000 W variants; the manual says 86 W fans
    {"VTR", 275, nullptr, 13, 81, 0, 500, 'O'},
    {"VTR", 300, nullptr, 13, 88, 0, 1670, 'T'},
    {"VTR", 350, nullptr, 13, 169, 0, 1670, 'O'},
    {"VTR", 500, nullptr, 13, 170, 0, 1670, 'O'},
    {"VTR", 500, "WH", 13, 170, 0, 0, 'O'},  // water coil
    {"VTR", 700, nullptr, 13, 169, 0, 0, 'O'},  // 1670 W heater as accessory
    {"VSR", 150, nullptr, 13, 86, 0, 500, 'C'},  // the leaflet says 35 W fans, the manual 86 W
    {"VSR", 200, nullptr, 13, 81, 0, 1000, 'O'},
    {"VSR", 300, nullptr, 13, 83, 0, 1670, 'T'},
    {"VSR", 400, nullptr, 13, 169, 0, 1670, 'O'},
    {"VSR", 500, nullptr, 13, 169, 4020, 1670, 'M'},
    {"VSR", 700, nullptr, 13, 170, 0, 1670, 'O'},
    {"VTC", 200, nullptr, 13, 81, 0, 0, 'O'},
    {"VTC", 300, nullptr, 13, 85, 0, 0, 'O'},  // 1670 W heater as accessory
    {"VTC", 500, nullptr, 13, 170, 0, 0, 'O'},  // 1670 W heater as accessory
    {"VTC", 500, "E", 13, 85, 0, 0, 'O'},
    {"VTC", 700, nullptr, 13, 170, 0, 0, 'O'},  // 4500 W heater as accessory
    {"VSC", 100, nullptr, 13, 27, 0, 0, 'O'},
    {"VSC", 200, nullptr, 13, 83, 0, 0, 'O'},
    {"VSC", 300, nullptr, 13, 115, 0, 0, 'O'},
};
static const PowerModel POWER_MODEL_FALLBACK = {"?", 0, nullptr, 13, 100, 0, 0, '-'};

/// The power model row for a model name such as "SAVE VSR 500" or "SAVE VTR 300 R". Falls back to generic values
/// (and sets *unknown to the name) for an unknown model; sets *unknown to an unknown variant token otherwise.
inline const PowerModel &find_power_model(const std::string &name, std::string *unknown = nullptr) {
  // Upper case, separators to spaces, and a space between letters and digits ("VSR500" -> "VSR 500").
  std::string s;
  for (char c : name) {
    c = std::toupper((unsigned char) c);
    if (!s.empty() && std::isalnum((unsigned char) c) && std::isalnum((unsigned char) s.back()) &&
        bool(std::isdigit((unsigned char) c)) != bool(std::isdigit((unsigned char) s.back())))
      s += ' ';
    s += std::isalnum((unsigned char) c) ? c : ' ';
  }
  std::vector<std::string> tokens;
  for (size_t i = 0; i < s.size();) {
    size_t j = s.find(' ', i);
    if (j == std::string::npos)
      j = s.size();
    if (j > i)
      tokens.push_back(s.substr(i, j - i));
    i = j + 1;
  }
  const char *family = nullptr;
  uint16_t size = 0;
  std::vector<std::string> rest;
  for (const auto &t : tokens) {
    if (family == nullptr) {
      for (const char *f : {"VTR", "VSR", "VTC", "VSC", "VR"})
        if (t == f)
          family = f;
    } else if (size == 0 && std::isdigit((unsigned char) t[0])) {
      size = std::atoi(t.c_str());
    } else if (size != 0 && t != "L" && t != "R" && t != "B" && t != "K" && t != "EL") {
      rest.push_back(t);
    }
  }
  const PowerModel *base = nullptr, *variant = nullptr;
  for (const auto &m : POWER_MODELS) {
    if (family == nullptr || std::strcmp(m.family, family) != 0 || m.size != size)
      continue;
    if (m.variant == nullptr)
      base = &m;
    else if (std::find(rest.begin(), rest.end(), m.variant) != rest.end())
      variant = &m;
  }
  if (base == nullptr) {
    if (unknown != nullptr)
      *unknown = name.empty() ? "(empty)" : name;
    return POWER_MODEL_FALLBACK;
  }
  for (const auto &t : rest) {
    if (variant == nullptr || t != variant->variant) {
      if (unknown != nullptr)
        *unknown = t;
      break;
    }
  }
  return variant != nullptr ? *variant : *base;
}

/// Power of one fan: from its speed when the rated speed is known, else from its output % (fitted on a VSR 500
/// between 44 and 69 %, capped at the rated power).
inline float fan_power(float fan_w, float rated_rpm, float rpm, float output_pct) {
  if (rated_rpm > 0) {
    const float r = rpm / rated_rpm;
    return std::clamp(fan_w * r * r * r, 0.0f, fan_w * 1.1f);
  }
  const float o = std::clamp(output_pct, 0.0f, 100.0f) / 100;
  return fan_w * std::min(1.0f, 1.59f * o * o * o);
}

/// Heater power at a mains voltage: the heater is resistive, rated at 230 V. A voltage outside 180-260 V (or NAN,
/// unknown) is ignored.
inline float heater_at_voltage(float heater_w, float volts) {
  if (!(volts >= 180 && volts <= 260))
    return heater_w;
  return heater_w * (volts / 230) * (volts / 230);
}

/// Average heater power at a triac output %, capped at full power.
inline float heater_power(float heater_w, float heater_pct, float scale = HEATER_DUTY_SCALE) {
  return heater_w * std::min(1.0f, scale * std::clamp(heater_pct, 0.0f, 100.0f) / 100);
}

/// The triac output at the start of the heater's current cycle: the value read closest after the unit's clock passed
/// second 0. NAN until a cycle has been seen.
struct HeaterCycle {
  float update(uint32_t now_ms, int32_t second, float pct) {
    const uint32_t start = now_ms - uint32_t(second) * 1000;
    // A new cycle when its start moved by more than half a minute (jitter between the clocks is about a second).
    if (std::isnan(this->pct) || uint32_t(start - this->start + 30000) > 60000)
      this->pct = pct;
    this->start = start;
    return this->pct;
  }
  uint32_t start{0};
  float pct{NAN};
};

}  // namespace esphome::systemair
