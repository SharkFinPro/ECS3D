#ifndef LIGHTINGMIGRATION_H
#define LIGHTINGMIGRATION_H

#include <memory>
#include <vector>

class AssetRegistry;
class ComponentRegistry;
class SceneAsset;

// The values that keep a scene lit in linear space looking as it did when lit in display space. Fitted against
// screenshots, so the constants have no derivation. A value that is negative or not finite is returned unchanged.
namespace lightingMigration {
  struct LightLevels {
    float ambient = 0.0f;
    float diffuse = 0.0f;
    float specular = 0.0f;
  };

  // The sRGB decode, also applied above 1.
  [[nodiscard]] float toLinear(float level);

  // A directional light, or one without a range.
  [[nodiscard]] LightLevels convertUnboundedLight(const LightLevels& light);

  // sunAmbient is the sum of the ambients of the scene's directional lights, as authored.
  [[nodiscard]] LightLevels convertRangedLight(const LightLevels& light, float sunAmbient);

  [[nodiscard]] float convertFogDensity(float density);

  // Negative stops darken, so they convert too.
  [[nodiscard]] float convertExposureEv(float exposureEv);

  [[nodiscard]] float convertBloomThreshold(float threshold);
}

// For a project saved before format version 2. Rewrites the light, fog and post processing values of the scenes and
// prefab bodies. A prefab takes the largest sun ambient of any scene. The scenes must not be running.
void migrateLighting(const std::vector<std::shared_ptr<SceneAsset>>& scenes, AssetRegistry& assets,
                     const std::shared_ptr<ComponentRegistry>& componentRegistry);

#endif //LIGHTINGMIGRATION_H
