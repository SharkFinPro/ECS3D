#ifndef POSTPROCESSING_H
#define POSTPROCESSING_H

#include "Component.h"
#include "PostProcessingRanges.h"
#include <glm/vec3.hpp>
#include <cstdint>

struct PostEffects {
  // Off applies everywhere; on applies in and around a box centered on the object.
  bool isVolume = false;
  // Full edge lengths along the object's rotated axes, multiplied per axis by the size of its world scale.
  glm::vec3 volumeSize{ 10.0f };
  float blendDistance = 1.0f;
  // Higher applies later, over lower.
  std::int32_t priority = 0;
  postProcessing::ToneMap toneMap = postProcessing::ToneMap::clamp;
  bool autoExposure = false;
  float exposureEv = 0.0f;
  bool bloom = false;
  float bloomIntensity = 0.05f;
  float bloomThreshold = 1.0f;

  bool operator==(const PostEffects&) const = default;
};

// Post processing a scene sets over the player's own. This is data only: the apps blend it for their camera.
class PostProcessing final : public Component {
public:
  static constexpr float minVolumeSize = 0.0f;
  static constexpr float maxVolumeSize = 1000000.0f;
  static constexpr float minBlendDistance = 0.0f;
  static constexpr float maxBlendDistance = 1000000.0f;

  PostProcessing();

  [[nodiscard]] PostEffects getEffects() const;

  // Field by field: a non-finite field or an unknown tone map keeps the held value, the rest is clamped.
  void setEffects(const PostEffects& effects);

  [[nodiscard]] nlohmann::json serialize() override;

  void loadFromJSON(const nlohmann::json& componentData) override;

  void pack(net::Message& message) const override;

  void unpack(net::MessageReader& messageReader) override;

private:
  ComponentVariable<PostEffects> m_effects{PostEffects{}};
};

#endif //POSTPROCESSING_H
