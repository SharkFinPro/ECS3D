#include "LightingMigration.h"
#include "PrefabConversion.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/Environment.h"
#include "objects/components/LightRenderer.h"
#include "objects/components/PostProcessing.h"
#include "scenes/SceneAsset.h"
#include <algorithm>
#include <cmath>

namespace {
  // The cosine a surface is matched at, the level a ranged light is matched at, and how much of the sun's ambient
  // lies under that light.
  constexpr float matchedCosine = 0.9f;
  constexpr float matchedLevel = 0.5f;
  constexpr float sunShare = 1.6f;
  constexpr float fogShare = 0.65f;
  constexpr float exposureScale = 2.2f;

  [[nodiscard]] bool isLevel(const float value)
  {
    return std::isfinite(value) && value >= 0.0f;
  }

  [[nodiscard]] bool isFinite(const lightingMigration::LightLevels& light)
  {
    return std::isfinite(light.ambient) && std::isfinite(light.diffuse) && std::isfinite(light.specular);
  }

  [[nodiscard]] float sunAmbientOf(const ObjectManager& objects)
  {
    float sum = 0.0f;

    for (const auto& object : objects.getAllObjects())
    {
      const auto light = object->getComponent<LightRenderer>(ComponentType::lightRenderer);

      if (light && light->getLightType() == LightType::directional && isLevel(light->getAmbient()))
      {
        sum += light->getAmbient();
      }
    }

    return sum;
  }

  [[nodiscard]] bool convertLight(LightRenderer& light, const float sunAmbient)
  {
    const lightingMigration::LightLevels held{ light.getAmbient(), light.getDiffuse(), light.getSpecular() };
    const bool ranged = light.getLightType() != LightType::directional && light.getRange() > 0.0f;
    const auto levels = ranged ? lightingMigration::convertRangedLight(held, sunAmbient)
                               : lightingMigration::convertUnboundedLight(held);

    light.setAmbient(levels.ambient);
    light.setDiffuse(levels.diffuse);
    light.setSpecular(levels.specular);

    return light.getAmbient() != held.ambient || light.getDiffuse() != held.diffuse ||
           light.getSpecular() != held.specular;
  }

  [[nodiscard]] bool convertFog(Environment& environment)
  {
    FogSettings fog = environment.getFog();
    const float held = fog.density;
    fog.density = lightingMigration::convertFogDensity(held);
    environment.setFog(fog);

    return fog.density != held;
  }

  [[nodiscard]] bool convertEffects(PostProcessing& postProcessing)
  {
    const PostEffects held = postProcessing.getEffects();
    PostEffects effects = held;
    effects.exposureEv = lightingMigration::convertExposureEv(held.exposureEv);
    effects.bloomThreshold = lightingMigration::convertBloomThreshold(held.bloomThreshold);
    postProcessing.setEffects(effects);

    return !(postProcessing.getEffects() == held);
  }

  // True when any value changed.
  [[nodiscard]] bool convertObjects(const ObjectManager& objects, const float sunAmbient)
  {
    bool changed = false;

    for (const auto& object : objects.getAllObjects())
    {
      if (const auto light = object->getComponent<LightRenderer>(ComponentType::lightRenderer))
      {
        changed = convertLight(*light, sunAmbient) || changed;
      }

      if (const auto environment = object->getComponent<Environment>(ComponentType::environment))
      {
        changed = convertFog(*environment) || changed;
      }

      if (const auto effects = object->getComponent<PostProcessing>(ComponentType::postProcessing))
      {
        changed = convertEffects(*effects) || changed;
      }
    }

    return changed;
  }
}

namespace lightingMigration {
  float toLinear(const float level)
  {
    if (!isLevel(level))
    {
      return level;
    }

    return level <= 0.04045f ? level / 12.92f : std::pow((level + 0.055f) / 1.055f, 2.4f);
  }

  LightLevels convertUnboundedLight(const LightLevels& light)
  {
    if (!isLevel(light.ambient) || !isLevel(light.diffuse))
    {
      return light;
    }

    const float ambient = toLinear(light.ambient);
    const float lit = toLinear(light.ambient + light.diffuse * matchedCosine);
    const LightLevels converted{ ambient, (lit - ambient) / matchedCosine, light.specular };

    return isFinite(converted) ? converted : light;
  }

  LightLevels convertRangedLight(const LightLevels& light, const float sunAmbient)
  {
    const float total = light.ambient + light.diffuse * matchedCosine;

    if (!isLevel(light.ambient) || !isLevel(light.diffuse) || !(total > 0.0f))
    {
      return light;
    }

    const float share = std::min(1.0f, matchedLevel / total);
    const float base = isLevel(sunAmbient) ? sunShare * sunAmbient : 0.0f;
    const float unlit = toLinear(base);
    const float filled = toLinear(base + light.ambient * share);
    const float lit = toLinear(base + total * share);

    LightLevels converted{ (filled - unlit) / share, (lit - filled) / (matchedCosine * share), light.specular };

    if (light.diffuse > 0.0f && isLevel(light.specular))
    {
      converted.specular = light.specular * std::min(1.0f, converted.diffuse / light.diffuse);
    }

    return isFinite(converted) ? converted : light;
  }

  float convertFogDensity(const float density)
  {
    return isLevel(density) ? fogShare * density : density;
  }

  float convertExposureEv(const float exposureEv)
  {
    if (!std::isfinite(exposureEv))
    {
      return exposureEv;
    }

    return std::clamp(exposureScale * exposureEv, postProcessing::minExposureEv, postProcessing::maxExposureEv);
  }

  float convertBloomThreshold(const float threshold)
  {
    return threshold < 1.0f ? toLinear(threshold) : threshold;
  }
}

void migrateLighting(const std::vector<std::shared_ptr<SceneAsset>>& scenes, AssetRegistry& assets,
                     const std::shared_ptr<ComponentRegistry>& componentRegistry)
{
  float largestSunAmbient = 0.0f;

  for (const auto& scene : scenes)
  {
    const ObjectManager& objects = *scene->getObjectManager();
    const float sunAmbient = sunAmbientOf(objects);
    largestSunAmbient = std::max(largestSunAmbient, sunAmbient);
    static_cast<void>(convertObjects(objects, sunAmbient));
  }

  convertPrefabBodies(assets, componentRegistry, "lighting", [largestSunAmbient](const ObjectManager& objects) {
    return convertObjects(objects, largestSunAmbient);
  });
}
