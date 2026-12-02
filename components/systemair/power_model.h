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

/// The heater's on-time is about 1.2 times the triac output register (2148). The firmware (v1.24.0) runs the heater as
/// slow PWM with an on-time of 0.6 x 2148 counter steps, a fixed constant for every unit; against a power meter on a
/// VSR 500 the cycle came out at about 50 steps, so 0.6 / 50 = 1.2 % per %, continuous from about 83 %. Measured
/// from 2.5 to 30 % (2026-12-02), and by stopwatch (20 % gave 14 s on per minute, 8 % gave 5 s).
static constexpr float HEATER_DUTY_SCALE = 1.2f;
/// With an electric heater (3001 = 1) the firmware also holds the heater stage active for 120 ticks (about 2 min)
/// after demand drops to 0. Against the power meter that showed as about 15 W more whenever the heater was active,
/// and nothing at a steady 0 %.

struct PowerModel {
  const char *family;   // VTR, VSR, VTC, VSC
  uint16_t size;
  const char *variant;  // nullptr: the base row; otherwise a token that must be in the model name
  float base_w;         // controller, one simple panel, one ESP32/RS-485 board
  float fan_w;          // per fan, P1 max
  uint16_t fan_rpm;     // at full output; 0 = unknown
  float heater_w;       // electric after-heater; 0 = none as standard (a water coil or an accessory)
  char source;          // M measured, O official data sheet, T third party, C sources disagree
  // Heater timing, measured on a VSR 500 (2026-12-02) and the same in every row unless a model is measured otherwise:
  float heater_scale = HEATER_DUTY_SCALE;  // heater on-time / triac output (2148)
  float heater_active_w = 15;              // extra draw while the heater stage is active (on, or in its hold)
  uint16_t heater_hold_s = 120;            // the firmware keeps the stage active this long after demand drops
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


inline float heater_power(float heater_w, float heater_pct, float scale = HEATER_DUTY_SCALE) {
  return heater_w * std::min(1.0f, scale * std::clamp(heater_pct, 0.0f, 100.0f) / 100);
}

/// Heater power including the stage's own draw while it is active: while the triac output is above 0, and for
/// hold_s after it last was. ms_since_active: time since the output was last above 0.
inline float heater_power(float heater_w, float heater_pct, float scale, float active_w, uint32_t ms_since_active,
                          uint16_t hold_s) {
  if (heater_w <= 0)
    return 0;
  const bool active = heater_pct > 0 || ms_since_active < uint32_t(hold_s) * 1000;
  return heater_power(heater_w, heater_pct, scale) + (active ? active_w : 0);
}

}  // namespace esphome::systemair
