#include "DefaultParticleLayers.h"
#include "DefaultProjectParts.h"
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>
#include <uuid.h>
#include <cstdint>
#include <string>
#include <vector>

namespace defaultproject {

ParticleColorKey colorKey(const float t, const float r, const float g, const float b, const float a)
{
  return { t, glm::vec4(r, g, b, a) };
}

// Fades in over the first part of a particle's life, holds, then fades out.
std::vector<ParticleColorKey> fadedColor(const float r, const float g, const float b, const float peak,
                                         const float fadeIn, const float fadeOut)
{
  return {
    colorKey(0.0f, r, g, b, 0.0f),
    colorKey(fadeIn, r, g, b, peak),
    colorKey(fadeOut, r, g, b, peak),
    colorKey(1.0f, r, g, b, 0.0f)
  };
}

namespace {

ParticleLayer withTexture(ParticleLayer layer, const std::string& texture, const uint32_t columns = 1,
                          const uint32_t rows = 1, const float framesPerSecond = 0.0f)
{
  layer.texture = uuids::uuid::from_string(texture);
  layer.flipbookColumns = columns;
  layer.flipbookRows = rows;
  layer.flipbookFps = framesPerSecond;
  return layer;
}

}

ParticleLayer torchFlame()
{
  ParticleLayer layer;
  layer.name = "Flame";
  layer.maxParticles = 120;
  layer.duration = 1.0f;
  layer.rate = 14.0f;
  layer.shape = ParticleShape::cone;
  layer.radius = 0.12f;
  layer.angle = 8.0f;
  layer.lifetime = { 0.7f, 1.0f };
  layer.speed = { 0.8f, 1.5f };
  layer.size = { 0.7f, 1.0f };
  layer.sizeOverLife = { { 0.0f, 0.6f }, { 0.35f, 1.0f }, { 1.0f, 0.7f } };
  layer.colorOverLife = {
    colorKey(0.0f, 1.0f, 0.75f, 0.35f, 0.0f),
    colorKey(0.1f, 1.0f, 0.7f, 0.3f, 0.9f),
    colorKey(0.6f, 1.0f, 0.45f, 0.1f, 0.8f),
    colorKey(1.0f, 0.8f, 0.15f, 0.02f, 0.0f)
  };
  layer.gravity = -0.03f;
  layer.noiseStrength = 0.3f;
  layer.noiseFrequency = 1.5f;
  return withTexture(layer, particleFlame4x4Texture, 4, 4);
}

ParticleLayer torchGlints()
{
  ParticleLayer layer;
  layer.name = "Glints";
  layer.maxParticles = 40;
  layer.duration = 1.0f;
  layer.rate = 5.0f;
  layer.shape = ParticleShape::cone;
  layer.radius = 0.15f;
  layer.angle = 20.0f;
  layer.lifetime = { 0.6f, 1.2f };
  layer.speed = { 1.5f, 3.0f };
  layer.size = { 0.12f, 0.2f };
  layer.colorOverLife = {
    colorKey(0.0f, 1.0f, 0.45f, 0.05f, 0.5f),
    colorKey(1.0f, 1.0f, 0.3f, 0.05f, 0.0f)
  };
  layer.gravity = -0.02f;
  layer.noiseStrength = 0.8f;
  layer.noiseFrequency = 1.5f;
  layer.blend = ParticleBlend::additive;
  layer.facing = ParticleFacing::velocity;
  return withTexture(layer, particleSparkTexture);
}

ParticleLayer billowingSmoke()
{
  ParticleLayer layer;
  layer.name = "Billows";
  layer.maxParticles = 150;
  layer.duration = 1.0f;
  layer.rate = 7.0f;
  layer.shape = ParticleShape::cone;
  layer.radius = 0.2f;
  layer.angle = 15.0f;
  layer.lifetime = { 3.5f, 5.0f };
  layer.speed = { 0.8f, 1.4f };
  layer.size = { 1.0f, 1.5f };
  layer.sizeOverLife = { { 0.0f, 0.5f }, { 1.0f, 2.4f } };
  layer.rotation = { 0.0f, 360.0f };
  layer.angularVelocity = { -20.0f, 20.0f };
  layer.colorOverLife = {
    colorKey(0.0f, 0.45f, 0.45f, 0.47f, 0.0f),
    colorKey(0.12f, 0.5f, 0.5f, 0.52f, 0.55f),
    colorKey(0.6f, 0.42f, 0.42f, 0.45f, 0.4f),
    colorKey(1.0f, 0.35f, 0.35f, 0.38f, 0.0f)
  };
  layer.drag = 0.5f;
  layer.constantForce = glm::vec3(0.1f, 0.25f, 0.05f);
  layer.noiseStrength = 0.5f;
  layer.noiseFrequency = 0.4f;
  return withTexture(layer, particleSmoke4x4Texture, 4, 4);
}

// One colored stream of sparkles. The twinkle sheet is 2 x 2 frames played in a loop.
ParticleLayer twinkles(const std::string& name, const glm::vec3& color, const float radius, const bool surface,
                       const float rate, const ParticleRange& size, const ParticleRange& speed)
{
  ParticleLayer layer;
  layer.name = name;
  layer.maxParticles = 150;
  layer.duration = 1.0f;
  layer.rate = rate;
  layer.shape = ParticleShape::sphere;
  layer.radius = radius;
  layer.emitFromSurface = surface;
  layer.randomDirection = true;
  layer.lifetime = { 1.2f, 2.0f };
  layer.speed = speed;
  layer.size = size;
  layer.sizeOverLife = { { 0.0f, 0.0f }, { 0.2f, 1.0f }, { 0.8f, 1.0f }, { 1.0f, 0.0f } };
  layer.rotation = { 0.0f, 360.0f };
  layer.angularVelocity = { -90.0f, 90.0f };
  layer.colorOverLife = fadedColor(color.r, color.g, color.b, 1.0f, 0.2f, 0.8f);
  layer.gravity = -0.01f;
  layer.noiseStrength = 0.6f;
  layer.noiseFrequency = 1.0f;
  return withTexture(layer, particleTwinkle2x2Texture, 2, 2, 8.0f);
}

ParticleLayer twinkleGlint(const float radius, const bool surface)
{
  auto layer = twinkles("Glint", { 1.0f, 0.7f, 0.1f }, radius, surface, 4.0f, { 0.15f, 0.25f }, { 0.05f, 0.2f });
  layer.colorOverLife = fadedColor(1.0f, 0.7f, 0.1f, 0.5f, 0.2f, 0.8f);
  layer.blend = ParticleBlend::additive;
  return layer;
}

ParticleLayer leaves(const std::string& name, const glm::vec3& color)
{
  ParticleLayer layer;
  layer.name = name;
  layer.maxParticles = 80;
  layer.duration = 1.0f;
  layer.rate = 5.0f;
  layer.shape = ParticleShape::box;
  layer.boxExtents = glm::vec3(4.0f, 0.2f, 4.0f);
  layer.lifetime = { 6.0f, 8.0f };
  layer.speed = { 0.0f, 0.0f };
  layer.size = { 0.35f, 0.55f };
  layer.rotation = { 0.0f, 360.0f };
  layer.angularVelocity = { -120.0f, 120.0f };
  layer.colorOverLife = fadedColor(color.r, color.g, color.b, 1.0f, 0.08f, 0.85f);
  layer.gravity = 0.03f;
  layer.drag = 0.8f;
  layer.noiseStrength = 1.5f;
  layer.noiseFrequency = 0.6f;
  return withTexture(layer, particleLeafTexture);
}

ParticleLayer snow()
{
  ParticleLayer layer;
  layer.name = "Flakes";
  layer.maxParticles = 1200;
  layer.duration = 1.0f;
  layer.rate = 90.0f;
  layer.shape = ParticleShape::box;
  layer.boxExtents = glm::vec3(8.0f, 0.2f, 8.0f);
  layer.lifetime = { 8.0f, 10.0f };
  layer.speed = { 0.0f, 0.0f };
  layer.size = { 0.18f, 0.32f };
  layer.rotation = { 0.0f, 360.0f };
  layer.angularVelocity = { -40.0f, 40.0f };
  layer.colorOverLife = fadedColor(0.95f, 0.97f, 1.0f, 0.9f, 0.05f, 0.9f);
  layer.gravity = 0.012f;
  layer.drag = 0.6f;
  layer.noiseStrength = 0.6f;
  layer.noiseFrequency = 0.5f;
  return withTexture(layer, particleSnowflakeTexture);
}

ParticleLayer risingBubbles()
{
  ParticleLayer layer;
  layer.name = "Bubbles";
  layer.maxParticles = 80;
  layer.duration = 1.0f;
  layer.rate = 5.0f;
  layer.shape = ParticleShape::cone;
  layer.radius = 0.5f;
  layer.angle = 12.0f;
  layer.lifetime = { 3.0f, 5.0f };
  layer.speed = { 0.3f, 0.7f };
  layer.size = { 0.25f, 0.5f };
  layer.sizeOverLife = { { 0.0f, 0.6f }, { 0.5f, 1.0f }, { 1.0f, 1.15f } };
  layer.colorOverLife = fadedColor(0.8f, 0.95f, 1.0f, 0.85f, 0.1f, 0.8f);
  layer.gravity = -0.012f;
  layer.drag = 0.4f;
  layer.noiseStrength = 0.8f;
  layer.noiseFrequency = 1.0f;
  return withTexture(layer, particleBubbleTexture);
}

ParticleLayer shockwaveRing()
{
  ParticleLayer layer;
  layer.name = "Shockwave";
  layer.maxParticles = 4;
  layer.duration = 0.5f;
  layer.looping = false;
  layer.rate = 0.0f;
  layer.bursts = { { 0.0f, 1 } };
  layer.shape = ParticleShape::point;
  layer.lifetime = { 0.8f, 0.8f };
  layer.speed = { 0.0f, 0.0f };
  layer.size = { 2.0f, 2.0f };
  layer.sizeOverLife = { { 0.0f, 0.15f }, { 0.2f, 0.7f }, { 1.0f, 3.0f } };
  layer.colorOverLife = {
    colorKey(0.0f, 1.0f, 0.85f, 0.5f, 0.9f),
    colorKey(0.5f, 1.0f, 0.6f, 0.25f, 0.6f),
    colorKey(1.0f, 0.8f, 0.3f, 0.1f, 0.0f)
  };
  layer.facing = ParticleFacing::horizontal;
  return withTexture(layer, particleRingTexture);
}

ParticleLayer fireball()
{
  ParticleLayer layer;
  layer.name = "Fireball";
  layer.maxParticles = 60;
  layer.duration = 0.5f;
  layer.looping = false;
  layer.rate = 0.0f;
  layer.bursts = { { 0.0f, 24 } };
  layer.shape = ParticleShape::sphere;
  layer.radius = 0.3f;
  layer.lifetime = { 0.4f, 0.8f };
  layer.speed = { 2.0f, 6.0f };
  layer.size = { 0.6f, 1.2f };
  layer.sizeOverLife = { { 0.0f, 0.6f }, { 0.3f, 1.0f }, { 1.0f, 1.4f } };
  layer.colorOverLife = {
    colorKey(0.0f, 1.0f, 0.7f, 0.2f, 0.9f),
    colorKey(0.4f, 0.95f, 0.35f, 0.08f, 0.7f),
    colorKey(1.0f, 0.25f, 0.1f, 0.05f, 0.0f)
  };
  layer.gravity = -0.05f;
  layer.drag = 2.0f;
  return withTexture(layer, particleGlowTexture);
}

ParticleLayer sparkSpray()
{
  ParticleLayer layer;
  layer.name = "Spark Spray";
  layer.maxParticles = 120;
  layer.duration = 0.5f;
  layer.looping = false;
  layer.rate = 0.0f;
  layer.bursts = { { 0.0f, 40 } };
  layer.shape = ParticleShape::cone;
  layer.radius = 0.2f;
  layer.angle = 60.0f;
  layer.lifetime = { 0.7f, 1.4f };
  layer.speed = { 5.0f, 12.0f };
  layer.size = { 0.15f, 0.3f };
  layer.colorOverLife = {
    colorKey(0.0f, 1.0f, 0.8f, 0.3f, 1.0f),
    colorKey(0.5f, 1.0f, 0.4f, 0.1f, 0.8f),
    colorKey(1.0f, 0.6f, 0.1f, 0.0f, 0.0f)
  };
  layer.gravity = 0.3f;
  layer.drag = 0.5f;
  layer.facing = ParticleFacing::velocity;
  return withTexture(layer, particleSparkTexture);
}

ParticleLayer firefliesLayer(const std::string& name, const glm::vec3& color, const float rate)
{
  ParticleLayer layer;
  layer.name = name;
  layer.maxParticles = 40;
  layer.duration = 1.0f;
  layer.rate = rate;
  layer.shape = ParticleShape::box;
  layer.boxExtents = glm::vec3(4.0f, 1.2f, 3.0f);
  layer.randomDirection = true;
  layer.lifetime = { 3.0f, 5.0f };
  layer.speed = { 0.2f, 0.5f };
  layer.size = { 0.3f, 0.5f };
  layer.colorOverLife = {
    colorKey(0.0f, color.r, color.g, color.b, 0.0f),
    colorKey(0.15f, color.r, color.g, color.b, 0.9f),
    colorKey(0.3f, color.r, color.g, color.b, 0.1f),
    colorKey(0.45f, color.r, color.g, color.b, 1.0f),
    colorKey(0.6f, color.r, color.g, color.b, 0.15f),
    colorKey(0.8f, color.r, color.g, color.b, 0.9f),
    colorKey(1.0f, color.r, color.g, color.b, 0.0f)
  };
  layer.noiseStrength = 1.2f;
  layer.noiseFrequency = 0.7f;
  return withTexture(layer, particleGlowTexture);
}

}
