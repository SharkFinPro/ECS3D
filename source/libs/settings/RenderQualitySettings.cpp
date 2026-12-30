#include "RenderQualitySettings.h"
#include "SettingsStore.h"
#include <algorithm>
#include <cmath>
#include <sstream>

namespace renderQualitySettings {
  namespace {
    // Read as a double so a huge hand-written number is clamped rather than converted out of range.
    [[nodiscard]] double readNumber(const SettingsStore& settings, const char* key, const double low,
                                    const double high, const double fallback)
    {
      const double value = settings.get<double>(key, fallback);

      return std::isnan(value) ? fallback : std::clamp(value, low, high);
    }

    [[nodiscard]] int supportedTextureSize(const double size)
    {
      const auto found = std::ranges::find_if(textureSizes, [size](const int supported) {
        return static_cast<double>(supported) == size;
      });

      return found != textureSizes.end() ? *found : 0;
    }
  }

  float snapPixelError(const float pixelError)
  {
    return std::round(pixelError * 10.0f) / 10.0f;
  }

  RenderQuality clamp(RenderQuality values)
  {
    const RenderQuality defaults;

    values.pixelError = std::isnan(values.pixelError)
      ? defaults.pixelError
      : snapPixelError(std::clamp(values.pixelError, minPixelError, maxPixelError));
    values.finestModelLevel = std::clamp(values.finestModelLevel, 0, maxModelLevel);
    values.maxTextureSize = supportedTextureSize(values.maxTextureSize);

    return values;
  }

  RenderQuality load(const SettingsStore& settings)
  {
    const RenderQuality defaults;

    return {
      .levelOfDetail = settings.get<bool>(levelOfDetailKey, defaults.levelOfDetail),
      .pixelError = snapPixelError(static_cast<float>(readNumber(settings, pixelErrorKey, minPixelError,
                                                                 maxPixelError, defaults.pixelError))),
      .finestModelLevel = static_cast<int>(readNumber(settings, finestModelLevelKey, 0, maxModelLevel,
                                                      defaults.finestModelLevel)),
      .maxTextureSize = supportedTextureSize(settings.get<double>(maxTextureSizeKey, defaults.maxTextureSize)),
      .compressTextures = settings.get<bool>(compressTexturesKey, defaults.compressTextures)
    };
  }

  void save(SettingsStore& settings, const RenderQuality& values)
  {
    const RenderQuality clamped = clamp(values);

    settings.set(levelOfDetailKey, clamped.levelOfDetail);
    settings.set(pixelErrorKey, clamped.pixelError);
    settings.set(finestModelLevelKey, clamped.finestModelLevel);
    settings.set(maxTextureSizeKey, clamped.maxTextureSize);
    settings.set(compressTexturesKey, clamped.compressTextures);
  }

  std::string describe(const RenderQuality& values)
  {
    std::ostringstream line;

    line << "level of detail ";
    if (values.levelOfDetail)
    {
      line << "on (" << values.pixelError << " px error, model level " << values.finestModelLevel << ")";
    }
    else
    {
      line << "off";
    }

    line << ", largest texture ";
    if (values.maxTextureSize > 0)
    {
      line << values.maxTextureSize;
    }
    else
    {
      line << "no limit";
    }

    line << ", texture compression " << (values.compressTextures ? "on" : "off");

    return line.str();
  }
}
