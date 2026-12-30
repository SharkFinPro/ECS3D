#ifndef ENVIRONMENT_H
#define ENVIRONMENT_H

#include "Component.h"
#include "FogSettings.h"
#include "SkySettings.h"

// The scene's surroundings. This is data only: the renderer draws the sky and the fog it describes.
class Environment final : public Component {
public:
  // The renderer's limits.
  static constexpr float minColor = 0.0f;
  static constexpr float maxColor = 1000.0f;
  static constexpr float minHorizonFalloff = 0.01f;
  static constexpr float maxHorizonFalloff = 1000.0f;
  static constexpr float minDiscRadius = 0.0f;
  static constexpr float maxDiscRadius = 90.0f;
  static constexpr float minDiscGlow = 0.0f;
  static constexpr float maxDiscGlow = 10.0f;
  static constexpr float minDiscGlowFalloff = 1.0f;
  static constexpr float maxDiscGlowFalloff = 10000.0f;
  static constexpr float minStarIntensity = 0.0f;
  static constexpr float maxStarIntensity = 1000.0f;
  static constexpr float minStarDensity = 0.0f;
  static constexpr float maxStarDensity = 1.0f;
  static constexpr float minFogColor = 0.0f;
  static constexpr float maxFogColor = 1.0f;
  static constexpr float minFogDensity = 0.0f;
  static constexpr float maxFogDensity = 10.0f;
  static constexpr float minFogHeightFalloff = 0.0f;
  static constexpr float maxFogHeightFalloff = 10.0f;
  static constexpr float minFogBaseHeight = -1000000.0f;
  static constexpr float maxFogBaseHeight = 1000000.0f;
  static constexpr float minFogAnisotropy = -0.9f;
  static constexpr float maxFogAnisotropy = 0.9f;
  static constexpr float minFogDistance = 1.0f;
  static constexpr float maxFogDistance = 1000000.0f;
  static constexpr float minFogAmbient = 0.0f;
  static constexpr float maxFogAmbient = 100.0f;

  Environment();

  [[nodiscard]] SkySettings getSky() const;

  // Field by field: a non-finite field or a zero disc direction keeps the held value, the rest is clamped.
  void setSky(const SkySettings& sky);
  // Whether setSky takes `direction` as the disc direction; it refuses a zero or non-finite one.
  [[nodiscard]] static bool acceptsDiscDirection(const glm::vec3& direction);

  [[nodiscard]] FogSettings getFog() const;

  // Field by field: a non-finite field keeps the held value, the rest is clamped.
  void setFog(const FogSettings& fog);

  [[nodiscard]] nlohmann::json serialize() override;

  void loadFromJSON(const nlohmann::json& componentData) override;

  void pack(net::Message& message) const override;

  void unpack(net::MessageReader& messageReader) override;

private:
  ComponentVariable<SkySettings> m_sky{SkySettings{}};
  ComponentVariable<FogSettings> m_fog{FogSettings{}};
};

#endif //ENVIRONMENT_H
