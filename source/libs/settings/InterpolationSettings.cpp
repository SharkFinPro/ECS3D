#include "InterpolationSettings.h"
#include "SettingsStore.h"
#include <algorithm>
#include <cmath>

namespace interpolationSettings {
  int readDelayMs(const SettingsStore& settings, const char* key)
  {
    // Read as a double so a hand-written huge or fractional number is clamped rather than converted out of range.
    const double value = settings.get<double>(key, static_cast<double>(defaultDelayMs));

    if (std::isnan(value))
    {
      return defaultDelayMs;
    }

    return static_cast<int>(std::clamp(value, static_cast<double>(minDelayMs), static_cast<double>(maxDelayMs)));
  }

  void writeDelayMs(SettingsStore& settings, const char* key, const int milliseconds)
  {
    settings.set(key, std::clamp(milliseconds, minDelayMs, maxDelayMs));
  }
}
