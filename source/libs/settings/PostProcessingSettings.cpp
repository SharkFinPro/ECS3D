#include "PostProcessingSettings.h"
#include "SettingsStore.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace postProcessingSettings {
  namespace {
    // The stored names, in ToneMap order.
    constexpr std::array<const char*, 4> toneMapNames { "clamp", "reinhard", "acesFitted", "khronosPbrNeutral" };

    [[nodiscard]] float clampNumber(const float value, const float low, const float high, const float fallback)
    {
      return std::isnan(value) ? fallback : std::clamp(value, low, high);
    }

    // Read as a double so a huge hand-written number is clamped rather than converted out of range.
    [[nodiscard]] float readNumber(const SettingsStore& settings, const char* key, const float low,
                                   const float high, const float fallback)
    {
      const double value = settings.get<double>(key, static_cast<double>(fallback));

      if (std::isnan(value))
      {
        return fallback;
      }

      return static_cast<float>(std::clamp(value, static_cast<double>(low), static_cast<double>(high)));
    }

    [[nodiscard]] ToneMap readToneMap(const SettingsStore& settings, const char* key)
    {
      const auto name = settings.get<std::string>(key, toneMapNames.front());

      for (std::size_t i = 0; i < toneMapNames.size(); ++i)
      {
        if (name == toneMapNames[i])
        {
          return static_cast<ToneMap>(i);
        }
      }

      return ToneMap::clamp;
    }

    [[nodiscard]] const char* toneMapName(const ToneMap toneMap)
    {
      const auto index = static_cast<std::size_t>(toneMap);

      return index < toneMapNames.size() ? toneMapNames[index] : toneMapNames.front();
    }
  }

  PostProcessing clamp(PostProcessing values)
  {
    const PostProcessing defaults;

    values.taaCurrentWeight = clampNumber(values.taaCurrentWeight, minTaaCurrentWeight, maxTaaCurrentWeight,
                                          defaults.taaCurrentWeight);
    values.exposureEv = clampNumber(values.exposureEv, minExposureEv, maxExposureEv, defaults.exposureEv);
    values.bloomIntensity = clampNumber(values.bloomIntensity, minBloomIntensity, maxBloomIntensity,
                                        defaults.bloomIntensity);
    values.bloomThreshold = clampNumber(values.bloomThreshold, minBloomThreshold, maxBloomThreshold,
                                        defaults.bloomThreshold);

    if (static_cast<std::size_t>(values.toneMap) >= toneMapNames.size())
    {
      values.toneMap = defaults.toneMap;
    }

    return values;
  }

  PostProcessing read(const SettingsStore& settings, const Keys& keys)
  {
    const PostProcessing defaults;

    return {
      .taa = settings.get<bool>(keys.taa, defaults.taa),
      .taaCurrentWeight = readNumber(settings, keys.taaCurrentWeight, minTaaCurrentWeight, maxTaaCurrentWeight,
                                     defaults.taaCurrentWeight),
      .toneMap = readToneMap(settings, keys.toneMap),
      .autoExposure = settings.get<bool>(keys.autoExposure, defaults.autoExposure),
      .exposureEv = readNumber(settings, keys.exposureEv, minExposureEv, maxExposureEv, defaults.exposureEv),
      .bloom = settings.get<bool>(keys.bloom, defaults.bloom),
      .bloomIntensity = readNumber(settings, keys.bloomIntensity, minBloomIntensity, maxBloomIntensity,
                                   defaults.bloomIntensity),
      .bloomThreshold = readNumber(settings, keys.bloomThreshold, minBloomThreshold, maxBloomThreshold,
                                   defaults.bloomThreshold)
    };
  }

  void write(SettingsStore& settings, const Keys& keys, const PostProcessing& values)
  {
    const PostProcessing clamped = clamp(values);

    settings.set(keys.taa, clamped.taa);
    settings.set(keys.taaCurrentWeight, clamped.taaCurrentWeight);
    settings.set(keys.toneMap, std::string(toneMapName(clamped.toneMap)));
    settings.set(keys.autoExposure, clamped.autoExposure);
    settings.set(keys.exposureEv, clamped.exposureEv);
    settings.set(keys.bloom, clamped.bloom);
    settings.set(keys.bloomIntensity, clamped.bloomIntensity);
    settings.set(keys.bloomThreshold, clamped.bloomThreshold);
  }

  std::string describe(const PostProcessing& values)
  {
    return std::string("TAA ") + (values.taa ? "on" : "off") + ", tone map " + toneMapName(values.toneMap)
      + ", " + (values.autoExposure ? "automatic" : "manual") + " exposure " + std::to_string(values.exposureEv)
      + " EV, bloom " + (values.bloom ? "on" : "off");
  }
}
