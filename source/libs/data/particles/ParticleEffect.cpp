#include "ParticleEffect.h"

#include "ParticleEffectCodec.h"

#include <nlohmann/json.hpp>
#include <algorithm>
#include <string>
#include <vector>

namespace {
  using json = nlohmann::json;
}

std::optional<float> ParticleEffect::finiteDuration() const
{
  float total = 0.0f;
  for (const auto& layer : layers)
  {
    if (layer.looping)
    {
      return std::nullopt;
    }

    float end = 0.0f;
    if (layer.rate > 0.0f)
    {
      end = layer.duration;
    }
    else if (!layer.bursts.empty())
    {
      for (const auto& burst : layer.bursts)
      {
        end = std::max(end, burst.time);
      }
    }
    else
    {
      continue;
    }

    total = std::max(total, end + layer.lifetime.max);
  }

  return total;
}

json ParticleEffect::serialize() const
{
  auto serializedLayers = json::array();
  for (const auto& layer : layers)
  {
    serializedLayers.push_back(particlecodec::layerToJSON(layer));
  }

  return {{"version", particlecodec::effectVersion}, {"layers", serializedLayers}};
}

std::optional<ParticleEffect> ParticleEffect::loadFromJSON(const json& body, std::vector<std::string>* warnings)
{
  if (!body.is_object() || !body.contains("layers") || !body.at("layers").is_array())
  {
    return std::nullopt;
  }

  particlecodec::readVersion(body, warnings);

  const auto& entries = body.at("layers");
  if (entries.size() > maxLayers)
  {
    if (warnings)
    {
      warnings->push_back("layers: too many layers, extra ones dropped");
    }
  }

  ParticleEffect effect;
  for (size_t i = 0; i < entries.size() && effect.layers.size() < maxLayers; ++i)
  {
    const std::string prefix = "layer " + std::to_string(i) + " ";
    if (!entries.at(i).is_object())
    {
      if (warnings)
      {
        warnings->push_back(prefix + "entry: not an object, dropped");
      }
      continue;
    }

    effect.layers.push_back(particlecodec::readLayer(entries.at(i), warnings, prefix));
  }

  if (effect.layers.empty())
  {
    return std::nullopt;
  }

  return effect;
}
