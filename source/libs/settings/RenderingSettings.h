#ifndef RENDERINGSETTINGS_H
#define RENDERINGSETTINGS_H

class SettingsStore;

// Per-user preference for how the scene is rendered.
namespace renderingSettings {
  enum class RenderingType { deferred, forward, rayTraced };

  inline constexpr RenderingType defaultRenderingType = RenderingType::deferred;

  // The client and the editor each remember their own choice.
  inline constexpr const char* clientKey = "client.display.renderingType";
  inline constexpr const char* editorKey = "editor.display.renderingType";

  // The stored name, also used in the startup log.
  [[nodiscard]] const char* name(RenderingType type);

  // A missing, mistyped or unknown value reads as the default.
  [[nodiscard]] RenderingType load(const SettingsStore& settings, const char* key);
  void save(SettingsStore& settings, const char* key, RenderingType type);

  // What a device can render: ray tracing falls back to the default where it is unsupported.
  [[nodiscard]] RenderingType supportedType(RenderingType type, bool rayTracingSupported);
}

#endif  // RENDERINGSETTINGS_H
