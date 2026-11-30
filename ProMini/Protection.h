#pragma once
// Provisional limits; verify against the lowest rated component before use.
static constexpr float MIN_VOLTAGE = 200.0f;
static constexpr float MAX_VOLTAGE = 250.0f;
static constexpr float MAX_CURRENT = 5.0f;
static constexpr float LOAD_CURRENT = 0.08f; // existing current deadband
static_assert(MIN_VOLTAGE > 0 && MAX_VOLTAGE > MIN_VOLTAGE && MAX_CURRENT > LOAD_CURRENT && LOAD_CURRENT >= 0, "Invalid protection limits");
inline const char* electricalFault(bool vValid, bool iValid, float v, float i) {
  if (!vValid || !iValid) return "sensor_unavailable";
  if (i > MAX_CURRENT) return "overcurrent";
  if (v > MAX_VOLTAGE) return "overvoltage";
  if (i >= LOAD_CURRENT && v < MIN_VOLTAGE) return "undervoltage";
  return nullptr;
}
