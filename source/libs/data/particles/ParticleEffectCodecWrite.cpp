#include "ParticleEffectCodec.h"

#include <nlohmann/json.hpp>
#include <array>
#include <cstddef>

namespace {
  using json = nlohmann::json;

  constexpr std::array<const char*, 4> shapeNames = {"point", "sphere", "cone", "box"};
  constexpr std::array<const char*, 2> blendNames = {"alpha", "additive"};
  constexpr std::array<const char*, 3> facingNames = {"camera", "velocity", "horizontal"};
  constexpr std::array<const char*, 2> spaceNames = {"world", "local"};

  template <size_t N, typename E>
  const char* enumName(const std::array<const char*, N>& names, const E value)
  {
    return names.at(static_cast<size_t>(value));
  }

  json rangeToJSON(const ParticleRange& range)
  {
    return {{"min", range.min}, {"max", range.max}};
  }

  json vec3ToJSON(const glm::vec3& value)
  {
    return json::array({value.x, value.y, value.z});
  }

  json curveToJSON(const std::vector<ParticleCurveKey>& keys)
  {
    auto result = json::array();
    for (const auto& key : keys)
    {
      result.push_back({{"t", key.t}, {"value", key.value}});
    }

    return result;
  }

  json burstsToJSON(const std::vector<ParticleBurst>& bursts)
  {
    auto result = json::array();
    for (const auto& burst : bursts)
    {
      result.push_back({{"time", burst.time}, {"count", burst.count}});
    }

    return result;
  }

  json colorKeysToJSON(const std::vector<ParticleColorKey>& keys)
  {
    auto result = json::array();
    for (const auto& key : keys)
    {
      result.push_back({{"t", key.t}, {"color", json::array({key.color.r, key.color.g, key.color.b, key.color.a})}});
    }

    return result;
  }

  json emissionToJSON(const ParticleLayer& layer)
  {
    return {
      {"name", layer.name},
      {"maxParticles", layer.maxParticles},
      {"duration", layer.duration},
      {"looping", layer.looping},
      {"prewarm", layer.prewarm},
      {"rate", layer.rate},
      {"bursts", burstsToJSON(layer.bursts)},
      {"shape", enumName(shapeNames, layer.shape)},
      {"radius", layer.radius},
      {"angle", layer.angle},
      {"boxExtents", vec3ToJSON(layer.boxExtents)},
      {"emitFromSurface", layer.emitFromSurface},
      {"randomDirection", layer.randomDirection}
    };
  }

  json motionToJSON(const ParticleLayer& layer)
  {
    return {
      {"lifetime", rangeToJSON(layer.lifetime)},
      {"speed", rangeToJSON(layer.speed)},
      {"size", rangeToJSON(layer.size)},
      {"rotation", rangeToJSON(layer.rotation)},
      {"angularVelocity", rangeToJSON(layer.angularVelocity)},
      {"colorOverLife", colorKeysToJSON(layer.colorOverLife)},
      {"sizeOverLife", curveToJSON(layer.sizeOverLife)},
      {"speedOverLife", curveToJSON(layer.speedOverLife)},
      {"gravity", layer.gravity},
      {"drag", layer.drag},
      {"constantForce", vec3ToJSON(layer.constantForce)},
      {"noiseStrength", layer.noiseStrength},
      {"noiseFrequency", layer.noiseFrequency}
    };
  }

  json lookToJSON(const ParticleLayer& layer)
  {
    json result = {
      {"flipbookColumns", layer.flipbookColumns},
      {"flipbookRows", layer.flipbookRows},
      {"flipbookFps", layer.flipbookFps},
      {"blend", enumName(blendNames, layer.blend)},
      {"facing", enumName(facingNames, layer.facing)},
      {"space", enumName(spaceNames, layer.space)}
    };

    if (layer.texture)
    {
      result["texture"] = uuids::to_string(*layer.texture);
    }

    return result;
  }
}

namespace particlecodec {
  json layerToJSON(const ParticleLayer& layer)
  {
    json result = emissionToJSON(layer);
    result.update(motionToJSON(layer));
    result.update(lookToJSON(layer));
    return result;
  }
}
