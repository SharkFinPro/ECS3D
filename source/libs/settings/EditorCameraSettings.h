#ifndef EDITORCAMERASETTINGS_H
#define EDITORCAMERASETTINGS_H

class SettingsStore;

// The editor viewport's free-fly camera preferences, stored so they can be matched to a scene's scale without a
// rebuild. The speed is the single multiplier vke::Camera::setSpeed scales movement, zoom and mouse-look by.
// The view distance is the far plane of its projection.
namespace editorCameraSettings {
  // vke::EngineConfig::Camera's own default (see VulkanEngine's EngineConfig.h) - kept equal here so an
  // editor that has never touched the setting renders at the same speed it always has.
  inline constexpr float defaultSpeed = 1.0f;

  // Loose enough to still be useful at both a prop's scale and a terrain's, tight enough that neither end
  // is a de facto "broken" value.
  inline constexpr float minSpeed = 0.1f;
  inline constexpr float maxSpeed = 20.0f;

  inline constexpr const char* key = "editor.viewport.cameraSpeed";

  // Clamps to [minSpeed, maxSpeed]. A non-finite input (a hand-edited settings file) returns
  // defaultSpeed instead of reaching vke::Camera::setSpeed, which multiplies it straight into position.
  [[nodiscard]] float clampSpeed(float speed);

  [[nodiscard]] float readSpeed(const SettingsStore& settings);

  void writeSpeed(SettingsStore& settings, float speed);

  inline constexpr float defaultViewDistance = 1000.0f;
  inline constexpr float minViewDistance = 100.0f;
  inline constexpr float maxViewDistance = 100000.0f;

  inline constexpr const char* viewDistanceKey = "editor.viewport.viewDistance";

  // Clamps to [minViewDistance, maxViewDistance]; a non-finite input returns defaultViewDistance.
  [[nodiscard]] float clampViewDistance(float viewDistance);

  [[nodiscard]] float readViewDistance(const SettingsStore& settings);

  void writeViewDistance(SettingsStore& settings, float viewDistance);
}

#endif  // EDITORCAMERASETTINGS_H
