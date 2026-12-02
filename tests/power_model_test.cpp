// Host check of the power model: c++ -std=c++17 -I components tests/power_model_test.cpp && ./a.out
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "systemair/power_model.h"

using namespace esphome::systemair;

static void expect(const char *name, const char *family, int size, const char *variant, bool warns) {
  std::string unknown;
  const PowerModel &m = find_power_model(name, &unknown);
  assert(std::strcmp(m.family, family) == 0 && m.size == size);
  assert(variant == nullptr ? m.variant == nullptr : std::strcmp(m.variant, variant) == 0);
  assert(unknown.empty() != warns);
}

// Total power of a VSR 500 with the table values, against the plug readings (at 235 V; the heater row at 230 V).
static float vsr500(float rpm_s, float rpm_e, float heater_pct) {
  // The triac output at the pulse start holds for the whole cycle, at 1 s polling and at 15 s polling.
  HeaterCycle c;
  assert(c.update(100000, 58, 30) == 30);
  assert(c.update(103000, 1, 20) == 20);   // wrapped: new cycle
  assert(c.update(110000, 8, 12) == 20);
  assert(c.update(161000, 59, 14) == 20);
  assert(c.update(162000, 0, 22) == 22);
  HeaterCycle d;
  assert(d.update(0, 10, 20) == 20);
  assert(d.update(15000, 25, 14) == 20);
  assert(d.update(45000, 55, 16) == 20);
  assert(d.update(60000, 10, 21) == 21);   // next cycle, first read 10 s in
  assert(d.update(4000000000u, 10, 5) == 5);  // after a long gap, a new cycle too
  const PowerModel &m = find_power_model("SAVE VSR 500");
  return m.base_w + fan_power(m.fan_w, m.fan_rpm, rpm_s, 0) + fan_power(m.fan_w, m.fan_rpm, rpm_e, 0) +
         heater_power(m.heater_w, heater_pct);
}

static bool within(float value, float measured, float pct) { return std::fabs(value - measured) <= measured * pct / 100; }

int main() {
  expect("SAVE VSR 500", "VSR", 500, nullptr, false);
  expect("SAVE VTR 300 R", "VTR", 300, nullptr, false);
  expect("SAVE VTR 150/K L", "VTR", 150, nullptr, false);
  expect("SAVE VTR 250/B", "VTR", 250, nullptr, false);
  expect("SAVE VTC 500 E", "VTC", 500, "E", false);
  expect("SAVE VTR 500 WH", "VTR", 500, "WH", false);
  expect("VSR500", "VSR", 500, nullptr, false);
  expect("save vsr 500 l", "VSR", 500, nullptr, false);
  expect("SAVE VTR 600", "?", 0, nullptr, true);
  expect("SAVE VTR 300 X", "VTR", 300, nullptr, true);
  expect("", "?", 0, nullptr, true);
  expect("\x01garbage", "?", 0, nullptr, true);
  assert(find_power_model("SAVE VTC 500 E").fan_w == 85);
  assert(find_power_model("SAVE VTR 500 WH").heater_w == 0);

  assert(within(vsr500(2100, 2100, 0), 61, 3));
  assert(within(vsr500(3180, 3240, 0), 186, 3));
  assert(within(vsr500(4080, 3960, 0), 348, 3));
  assert(within(vsr500(3180, 3240, 100), 186 + 1670, 3));
  assert(vsr500(0, 0, 0) == 13);
  assert(vsr500(9000, 0, 0) == 13 + 169 * 1.1f);  // clamped
  // Heater on-time is 1.2x the triac output, capped at full power.
  assert(std::fabs(heater_power(1670, 20) - 1670 * 0.24f) < 0.1f);
  assert(heater_power(1670, 90) == 1670);
  assert(heater_power(1670, 20, 1) == 334);
  const PowerModel &m = find_power_model("SAVE VSR 500");
  assert(m.heater_scale == 1.2f);

  // Heater power follows the voltage squared; unknown or implausible voltages keep the rating.
  assert(std::fabs(heater_at_voltage(1670, 235.4f) - 1749.4f) < 1);
  assert(heater_at_voltage(1670, 230) == 1670);
  assert(heater_at_voltage(1670, NAN) == 1670);
  assert(heater_at_voltage(1670, 0) == 1670);
  assert(heater_at_voltage(1670, 400) == 1670);

  // Without a rated speed: from output %, capped at the rated power.
  assert(within(13 + 2 * fan_power(169, 0, 0, 44), 61, 5));
  assert(fan_power(169, 0, 0, 100) == 169);

  std::puts("power model OK");
}
