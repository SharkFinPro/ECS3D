#include "AudioSettings.h"
#include "SettingsStore.h"
#include <algorithm>
#include <cmath>

namespace audioSettings {
  namespace {
    // A double, so that a huge hand-written number is clamped before it is narrowed.
    [[nodiscard]] float clampVolume(const double value)
    {
      if (!std::isfinite(value))
      {
        return maxVolume;
      }

      return static_cast<float>(std::clamp(value, static_cast<double>(minVolume), static_cast<double>(maxVolume)));
    }

    [[nodiscard]] float readVolume(const SettingsStore& settings, const char* key)
    {
      return clampVolume(settings.get<double>(key, static_cast<double>(maxVolume)));
    }
  }

  Volumes clamp(const Volumes values)
  {
    return {
      .master = clampVolume(values.master),
      .music = clampVolume(values.music),
      .effects = clampVolume(values.effects),
      .voice = clampVolume(values.voice),
      .ambience = clampVolume(values.ambience)
    };
  }

  Volumes load(const SettingsStore& settings, const Keys& keys)
  {
    return {
      .master = readVolume(settings, keys.master),
      .music = readVolume(settings, keys.music),
      .effects = readVolume(settings, keys.effects),
      .voice = readVolume(settings, keys.voice),
      .ambience = readVolume(settings, keys.ambience)
    };
  }

  void save(SettingsStore& settings, const Keys& keys, const Volumes& values)
  {
    const Volumes clamped = clamp(values);

    settings.set(keys.master, clamped.master);
    settings.set(keys.music, clamped.music);
    settings.set(keys.effects, clamped.effects);
    settings.set(keys.voice, clamped.voice);
    settings.set(keys.ambience, clamped.ambience);
  }
}
