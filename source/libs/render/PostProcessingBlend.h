#ifndef POSTPROCESSINGBLEND_H
#define POSTPROCESSINGBLEND_H

#include "RenderComponents.h"
#include <PostProcessingSettings.h>
#include <objects/ObjectManager.h>
#include <objects/components/PostProcessing.h>
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/mat4x4.hpp>
#include <glm/matrix.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <utility>
#include <vector>

// Included only by the apps, like PostProcessingConversion.h: ECS3DRender does not depend on ECS3DSettings.

[[nodiscard]] inline glm::vec3 cameraPositionOf(const glm::mat4& view)
{
  return glm::vec3(glm::inverse(view)[3]);
}

// 1 everywhere for a global component and inside a volume, falling smoothly to 0 across blendDistance outside.
[[nodiscard]] inline float postProcessingWeight(const PostEffects& effects, const Transform* transform,
                                                const glm::vec3& camera)
{
  if (!effects.isVolume)
  {
    return 1.0f;
  }

  if (!transform)
  {
    return 0.0f;
  }

  const glm::vec3 local = glm::inverse(transform->getOrientation()) * (camera - transform->getPosition());
  const glm::vec3 outside = glm::max(glm::abs(local) - effects.volumeSize * 0.5f, glm::vec3(0.0f));
  const float distance = glm::length(outside);

  if (distance <= 0.0f)
  {
    return 1.0f;
  }

  if (distance >= effects.blendDistance)
  {
    return 0.0f;
  }

  const float t = 1.0f - distance / effects.blendDistance;

  return t * t * (3.0f - 2.0f * t);
}

// Numbers blend linearly and a disabled bloom counts as intensity 0; the choices switch halfway.
inline void blendPostEffects(postProcessingSettings::PostProcessing& values, const PostEffects& effects,
                             const float weight)
{
  const float intensity = glm::mix(values.bloom ? values.bloomIntensity : 0.0f,
                                   effects.bloom ? effects.bloomIntensity : 0.0f, weight);

  values.bloom = intensity > 0.0f;
  values.bloomIntensity = intensity;
  values.bloomThreshold = glm::mix(values.bloomThreshold, effects.bloomThreshold, weight);
  values.exposureEv = glm::mix(values.exposureEv, effects.exposureEv, weight);

  if (weight >= 0.5f)
  {
    values.toneMap = effects.toneMap;
    values.autoExposure = effects.autoExposure;
  }
}

// The player's settings with the scene's PostProcessing components applied over them for a camera position, in
// rising priority (ties in the object list's order). objects is null without a scene.
[[nodiscard]] inline postProcessingSettings::PostProcessing blendPostProcessing(
  postProcessingSettings::PostProcessing values, const ObjectManager* objects, const glm::vec3& camera,
  const ScenePreviewOverlay* preview = nullptr)
{
  if (!objects)
  {
    return values;
  }

  std::vector<std::pair<PostEffects, float>> applied;

  for (const auto& object : objects->getAllObjects())
  {
    if (!object->getComponents().contains(ComponentType::postProcessing))
    {
      continue;
    }

    const auto found = gatherRenderComponents(*object, preview);
    const PostEffects effects = found.postProcessing->getEffects();

    if (const float weight = postProcessingWeight(effects, found.transform, camera); weight > 0.0f)
    {
      applied.emplace_back(effects, weight);
    }
  }

  std::ranges::stable_sort(applied, {}, [](const auto& entry) { return entry.first.priority; });

  for (const auto& [effects, weight] : applied)
  {
    blendPostEffects(values, effects, weight);
  }

  return values;
}

#endif  // POSTPROCESSINGBLEND_H
