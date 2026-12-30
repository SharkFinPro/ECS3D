#include "EditorCameraSettings.h"
#include "SettingsStore.h"
#include <algorithm>
#include <cmath>

namespace editorCameraSettings {
  float clampSpeed(const float speed)
  {
    if (!std::isfinite(speed))
    {
      return defaultSpeed;
    }

    return std::clamp(speed, minSpeed, maxSpeed);
  }

  float readSpeed(const SettingsStore& settings)
  {
    return clampSpeed(settings.get<float>(key, defaultSpeed));
  }

  void writeSpeed(SettingsStore& settings, const float speed)
  {
    settings.set(key, clampSpeed(speed));
  }

  float clampViewDistance(const float viewDistance)
  {
    if (!std::isfinite(viewDistance))
    {
      return defaultViewDistance;
    }

    return std::clamp(viewDistance, minViewDistance, maxViewDistance);
  }

  float readViewDistance(const SettingsStore& settings)
  {
    return clampViewDistance(settings.get<float>(viewDistanceKey, defaultViewDistance));
  }

  void writeViewDistance(SettingsStore& settings, const float viewDistance)
  {
    settings.set(viewDistanceKey, clampViewDistance(viewDistance));
  }
}
