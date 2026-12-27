#include "RenderingSettings.h"
#include "SettingsStore.h"
#include <array>
#include <cstddef>
#include <string>

namespace renderingSettings {
  namespace {
    // The stored names, in RenderingType order.
    constexpr std::array<const char*, 3> typeNames { "deferred", "forward", "rayTraced" };
  }

  const char* name(const RenderingType type)
  {
    const auto index = static_cast<std::size_t>(type);

    return index < typeNames.size() ? typeNames[index] : typeNames.front();
  }

  RenderingType load(const SettingsStore& settings, const char* key)
  {
    const auto stored = settings.get<std::string>(key, name(defaultRenderingType));

    for (std::size_t i = 0; i < typeNames.size(); ++i)
    {
      if (stored == typeNames[i])
      {
        return static_cast<RenderingType>(i);
      }
    }

    return defaultRenderingType;
  }

  void save(SettingsStore& settings, const char* key, const RenderingType type)
  {
    settings.set(key, std::string(name(type)));
  }

  RenderingType supportedType(const RenderingType type, const bool rayTracingSupported)
  {
    return type == RenderingType::rayTraced && !rayTracingSupported ? defaultRenderingType : type;
  }
}
