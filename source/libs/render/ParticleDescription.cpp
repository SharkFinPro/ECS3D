#include "ParticleDescription.h"

#include <WorldUnits.h>
#include <glm/common.hpp>
#include <glm/trigonometric.hpp>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

namespace {
  constexpr double maxFrameDelta = 0.25;

  // The renderer needs a cone half angle strictly below pi.
  constexpr float maxConeAngle = 3.14159f;

  float finiteOr(const float value, const float fallback)
  {
    return std::isfinite(value) ? value : fallback;
  }

  float atLeast(const float value, const float lowest)
  {
    return std::max(finiteOr(value, lowest), lowest);
  }

  vke::ParticleRange orderedRange(const float first, const float second)
  {
    return {std::min(first, second), std::max(first, second)};
  }

  vke::ParticleRange mapRange(const ParticleRange& range, const float lowest)
  {
    return orderedRange(atLeast(range.min, lowest), atLeast(range.max, lowest));
  }

  vke::ParticleRange mapAngleRange(const ParticleRange& degrees)
  {
    return orderedRange(glm::radians(finiteOr(degrees.min, 0.0f)), glm::radians(finiteOr(degrees.max, 0.0f)));
  }

  vke::ParticleEmitterShape mapShape(const ParticleShape shape)
  {
    switch (shape)
    {
      case ParticleShape::point: return vke::ParticleEmitterShape::point;
      case ParticleShape::sphere: return vke::ParticleEmitterShape::sphere;
      case ParticleShape::cone: return vke::ParticleEmitterShape::cone;
      case ParticleShape::box: return vke::ParticleEmitterShape::box;
    }

    return vke::ParticleEmitterShape::point;
  }

  vke::ParticleBlend mapBlend(const ParticleBlend blend)
  {
    return blend == ParticleBlend::additive ? vke::ParticleBlend::additive : vke::ParticleBlend::alpha;
  }

  vke::ParticleFacing mapFacing(const ParticleFacing facing)
  {
    switch (facing)
    {
      case ParticleFacing::camera: return vke::ParticleFacing::camera;
      case ParticleFacing::velocity: return vke::ParticleFacing::velocity;
      case ParticleFacing::horizontal: return vke::ParticleFacing::horizontal;
    }

    return vke::ParticleFacing::camera;
  }

  vke::ParticleSimulationSpace mapSpace(const ParticleSpace space)
  {
    return space == ParticleSpace::local ? vke::ParticleSimulationSpace::local : vke::ParticleSimulationSpace::world;
  }

  // The renderer needs keys in time order and at most MAX_PARTICLE_CURVE_KEYS of them.
  template <typename Key>
  void finishKeys(std::vector<Key>& keys)
  {
    std::stable_sort(keys.begin(), keys.end(), [](const Key& a, const Key& b) { return a.time < b.time; });

    if (keys.size() > vke::MAX_PARTICLE_CURVE_KEYS)
    {
      keys.resize(vke::MAX_PARTICLE_CURVE_KEYS);
    }
  }

  float keyTime(const float t)
  {
    return glm::clamp(finiteOr(t, 0.0f), 0.0f, 1.0f);
  }

  std::vector<vke::ParticleColorKey> mapColors(const std::vector<ParticleColorKey>& keys)
  {
    std::vector<vke::ParticleColorKey> mapped;

    // An empty gradient means white fading out here, but opaque white in the renderer.
    if (keys.empty())
    {
      mapped.push_back({0.0f, glm::vec4(1.0f)});
      mapped.push_back({1.0f, glm::vec4(1.0f, 1.0f, 1.0f, 0.0f)});
      return mapped;
    }

    for (const auto& key : keys)
    {
      const glm::vec4 color(atLeast(key.color.r, 0.0f), atLeast(key.color.g, 0.0f), atLeast(key.color.b, 0.0f),
                            glm::clamp(finiteOr(key.color.a, 1.0f), 0.0f, 1.0f));
      mapped.push_back({keyTime(key.t), color});
    }

    finishKeys(mapped);
    return mapped;
  }

  std::vector<vke::ParticleCurveKey> mapCurve(const std::vector<ParticleCurveKey>& keys)
  {
    std::vector<vke::ParticleCurveKey> mapped;

    for (const auto& key : keys)
    {
      mapped.push_back({keyTime(key.t), atLeast(key.value, 0.0f)});
    }

    finishKeys(mapped);
    return mapped;
  }

  std::vector<vke::ParticleBurst> mapBursts(const std::vector<ParticleBurst>& bursts, const float duration)
  {
    std::vector<vke::ParticleBurst> mapped;

    for (const auto& burst : bursts)
    {
      if (burst.count == 0 || !std::isfinite(burst.time) || burst.time < 0.0f || !(burst.time < duration))
      {
        continue;
      }

      if (mapped.size() < vke::MAX_PARTICLE_BURSTS)
      {
        mapped.push_back({burst.time, burst.count});
      }
    }

    return mapped;
  }

  uint32_t scaleCount(const uint32_t count, const float amount)
  {
    return std::max<uint32_t>(static_cast<uint32_t>(std::llround(static_cast<double>(count) * amount)), 1);
  }

  vke::ParticleShapeDescription mapShapeDescription(const ParticleLayer& layer)
  {
    vke::ParticleShapeDescription shape;
    shape.type = mapShape(layer.shape);
    shape.radius = atLeast(layer.radius, 0.0f);
    shape.coneAngle = glm::clamp(glm::radians(finiteOr(layer.angle, 0.0f)), 0.0f, maxConeAngle);
    // The layer stores half extents (as the box collider does); the renderer takes the whole box.
    shape.boxSize = {atLeast(layer.boxExtents.x, 0.0f) * 2.0f, atLeast(layer.boxExtents.y, 0.0f) * 2.0f,
                     atLeast(layer.boxExtents.z, 0.0f) * 2.0f};
    shape.surfaceOnly = layer.emitFromSurface;
    shape.randomDirection = layer.randomDirection;
    return shape;
  }
}

vke::ParticleEmitterDescription describeParticleLayer(const ParticleLayer& layer,
                                                      std::shared_ptr<vke::Texture2D> texture)
{
  vke::ParticleEmitterDescription description;

  description.maxParticles = std::clamp<uint32_t>(layer.maxParticles, 1, vke::MAX_PARTICLE_CAPACITY);
  description.duration = std::max(finiteOr(layer.duration, ParticleLayer::minDuration), ParticleLayer::minDuration);
  description.looping = layer.looping;
  description.prewarm = layer.prewarm;
  description.rate = atLeast(layer.rate, 0.0f);
  description.bursts = mapBursts(layer.bursts, description.duration);
  description.shape = mapShapeDescription(layer);

  description.lifetime = mapRange(layer.lifetime, ParticleLayer::minLifetime);
  // The renderer has no backward emission, so a negative speed becomes zero.
  description.speed = mapRange(layer.speed, 0.0f);
  description.size = mapRange(layer.size, 0.0f);

  description.rotation = mapAngleRange(layer.rotation);
  description.angularVelocity = mapAngleRange(layer.angularVelocity);

  description.colorOverLife = mapColors(layer.colorOverLife);
  description.sizeOverLife = mapCurve(layer.sizeOverLife);
  description.speedOverLife = mapCurve(layer.speedOverLife);

  // A rigid body falls at 9.81 m/s^2, which is worldUnitsPerMeter times the renderer's 9.81 world units/s^2, so
  // scaling makes a layer gravity of 1 fall like a body.
  description.gravityMultiplier = finiteOr(layer.gravity, 0.0f) * worldUnitsPerMeter;
  description.drag = atLeast(layer.drag, 0.0f);
  description.constantForce = {finiteOr(layer.constantForce.x, 0.0f), finiteOr(layer.constantForce.y, 0.0f),
                               finiteOr(layer.constantForce.z, 0.0f)};
  description.noiseStrength = atLeast(layer.noiseStrength, 0.0f);
  description.noiseFrequency = atLeast(layer.noiseFrequency, 0.0f);

  description.texture = std::move(texture);
  description.flipbook.columns = std::max<uint32_t>(layer.flipbookColumns, 1);
  description.flipbook.rows = std::max<uint32_t>(layer.flipbookRows, 1);
  description.flipbook.frameRate = atLeast(layer.flipbookFps, 0.0f);

  description.blend = mapBlend(layer.blend);
  description.facing = mapFacing(layer.facing);
  description.space = mapSpace(layer.space);

  return description;
}

void scaleParticleAmount(vke::ParticleEmitterDescription& description, const float amount)
{
  // Also leaves a NaN alone.
  if (!(amount < 1.0f))
  {
    return;
  }

  const float share = std::max(amount, 0.0f);

  description.rate *= share;
  description.maxParticles = scaleCount(description.maxParticles, share);

  for (auto& burst : description.bursts)
  {
    burst.count = scaleCount(burst.count, share);
  }
}

uint32_t particleSeed(const uuids::uuid& object, const std::size_t layerIndex)
{
  // FNV-1a over the uuid bytes and the layer index.
  uint32_t hash = 2166136261u;

  const auto mix = [&hash](const uint32_t byte)
  {
    hash = (hash ^ byte) * 16777619u;
  };

  for (const auto byte : object.as_bytes())
  {
    mix(static_cast<uint32_t>(byte));
  }

  for (std::size_t shift = 0; shift < 32; shift += 8)
  {
    mix(static_cast<uint32_t>(layerIndex >> shift) & 0xFFu);
  }

  return hash;
}

float clampParticleFrameDelta(const double seconds)
{
  if (!std::isfinite(seconds))
  {
    return 0.0f;
  }

  return static_cast<float>(std::clamp(seconds, 0.0, maxFrameDelta));
}
