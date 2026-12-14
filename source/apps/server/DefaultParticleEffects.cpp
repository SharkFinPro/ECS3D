#include "DefaultProjectParts.h"
#include <particles/ParticleEffect.h>
#include <nlohmann/json.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>
#include <uuid.h>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

using nlohmann::json;

// The built-in project's sample effects. Speed, size, radius and constant force are world units (5 per meter);
// gravity is a multiple of world gravity, so 0.1 pulls at about 5 units per second squared. The sample scenes are
// bright days, which saturates additive particles to white, so only small glints blend additively.
namespace defaultproject {

namespace {

ParticleColorKey colorKey(const float t, const float r, const float g, const float b, const float a)
{
  return { t, glm::vec4(r, g, b, a) };
}

// Fades in over the first part of a particle's life, holds, then fades out.
std::vector<ParticleColorKey> fadedColor(const float r, const float g, const float b, const float peak,
                                         const float fadeIn = 0.15f, const float fadeOut = 0.8f)
{
  return {
    colorKey(0.0f, r, g, b, 0.0f),
    colorKey(fadeIn, r, g, b, peak),
    colorKey(fadeOut, r, g, b, peak),
    colorKey(1.0f, r, g, b, 0.0f)
  };
}

ParticleLayer withTexture(ParticleLayer layer, const std::string& texture, const uint32_t columns = 1,
                          const uint32_t rows = 1, const float framesPerSecond = 0.0f)
{
  layer.texture = uuids::uuid::from_string(texture);
  layer.flipbookColumns = columns;
  layer.flipbookRows = rows;
  layer.flipbookFps = framesPerSecond;
  return layer;
}

json effectAsset(const std::string& name, const std::string& uuid, std::vector<ParticleLayer> layers)
{
  ParticleEffect effect;
  effect.layers = std::move(layers);

  return { { "name", name }, { "uuid", uuid }, { "body", effect.serialize() } };
}

ParticleLayer flames()
{
  ParticleLayer layer;
  layer.name = "Flames";
  layer.maxParticles = 400;
  layer.duration = 1.0f;
  layer.rate = 30.0f;
  layer.shape = ParticleShape::cone;
  layer.radius = 0.3f;
  layer.angle = 12.0f;
  layer.lifetime = { 0.6f, 1.0f };
  layer.speed = { 1.0f, 2.0f };
  layer.size = { 0.6f, 0.9f };
  layer.sizeOverLife = { { 0.0f, 1.0f }, { 0.6f, 0.8f }, { 1.0f, 0.1f } };
  layer.colorOverLife = {
    colorKey(0.0f, 1.0f, 0.55f, 0.15f, 0.45f),
    colorKey(0.4f, 1.0f, 0.3f, 0.05f, 0.35f),
    colorKey(1.0f, 0.6f, 0.05f, 0.0f, 0.0f)
  };
  layer.gravity = -0.05f;
  layer.noiseStrength = 0.4f;
  layer.noiseFrequency = 2.0f;
  return layer;
}

ParticleLayer embers()
{
  ParticleLayer layer;
  layer.name = "Embers";
  layer.maxParticles = 60;
  layer.duration = 1.0f;
  layer.rate = 6.0f;
  layer.shape = ParticleShape::cone;
  layer.radius = 0.2f;
  layer.angle = 25.0f;
  layer.lifetime = { 1.0f, 1.6f };
  layer.speed = { 0.8f, 1.5f };
  layer.size = { 0.08f, 0.15f };
  layer.colorOverLife = {
    colorKey(0.0f, 1.0f, 0.6f, 0.2f, 1.0f),
    colorKey(0.6f, 1.0f, 0.3f, 0.05f, 0.8f),
    colorKey(1.0f, 0.6f, 0.1f, 0.0f, 0.0f)
  };
  layer.gravity = -0.02f;
  layer.noiseStrength = 1.5f;
  layer.noiseFrequency = 1.5f;
  return layer;
}

ParticleLayer smoke()
{
  ParticleLayer layer;
  layer.name = "Smoke";
  layer.maxParticles = 200;
  layer.duration = 1.0f;
  layer.rate = 12.0f;
  layer.shape = ParticleShape::cone;
  layer.radius = 0.1f;
  layer.angle = 10.0f;
  layer.lifetime = { 3.0f, 5.0f };
  layer.speed = { 1.0f, 1.6f };
  layer.size = { 0.8f, 1.2f };
  layer.sizeOverLife = { { 0.0f, 0.4f }, { 1.0f, 2.2f } };
  layer.rotation = { 0.0f, 360.0f };
  layer.angularVelocity = { -30.0f, 30.0f };
  layer.colorOverLife = {
    colorKey(0.0f, 0.35f, 0.35f, 0.35f, 0.0f),
    colorKey(0.2f, 0.45f, 0.45f, 0.45f, 0.5f),
    colorKey(1.0f, 0.6f, 0.6f, 0.6f, 0.0f)
  };
  layer.drag = 0.4f;
  layer.constantForce = glm::vec3(0.0f, 0.3f, 0.0f);
  layer.noiseStrength = 0.6f;
  layer.noiseFrequency = 0.5f;
  return layer;
}

ParticleLayer sparks()
{
  ParticleLayer layer;
  layer.name = "Sparks";
  layer.maxParticles = 600;
  layer.duration = 1.0f;
  layer.rate = 30.0f;
  layer.bursts = { { 0.0f, 15 } };
  layer.shape = ParticleShape::cone;
  layer.radius = 0.1f;
  layer.angle = 30.0f;
  layer.lifetime = { 0.8f, 1.4f };
  layer.speed = { 6.0f, 12.0f };
  layer.size = { 0.12f, 0.2f };
  layer.colorOverLife = {
    colorKey(0.0f, 1.0f, 0.7f, 0.25f, 0.9f),
    colorKey(0.5f, 1.0f, 0.4f, 0.08f, 0.8f),
    colorKey(1.0f, 0.6f, 0.1f, 0.0f, 0.0f)
  };
  layer.gravity = 0.4f;
  layer.facing = ParticleFacing::velocity;
  return layer;
}

ParticleLayer debris()
{
  ParticleLayer layer;
  layer.name = "Debris";
  layer.maxParticles = 200;
  layer.duration = 0.5f;
  layer.looping = false;
  layer.rate = 0.0f;
  layer.bursts = { { 0.0f, 90 } };
  layer.shape = ParticleShape::cone;
  layer.radius = 0.4f;
  layer.angle = 65.0f;
  layer.lifetime = { 1.5f, 2.5f };
  layer.speed = { 6.0f, 14.0f };
  layer.size = { 0.15f, 0.35f };
  layer.rotation = { 0.0f, 360.0f };
  layer.angularVelocity = { -360.0f, 360.0f };
  layer.colorOverLife = {
    colorKey(0.0f, 0.4f, 0.3f, 0.2f, 1.0f),
    colorKey(0.7f, 0.3f, 0.3f, 0.3f, 1.0f),
    colorKey(1.0f, 0.25f, 0.25f, 0.25f, 0.0f)
  };
  layer.gravity = 0.3f;
  layer.drag = 0.2f;
  return layer;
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

ParticleLayer fountainJet()
{
  ParticleLayer layer;
  layer.name = "Jet";
  layer.maxParticles = 300;
  layer.duration = 1.0f;
  layer.rate = 90.0f;
  layer.shape = ParticleShape::cone;
  layer.radius = 0.1f;
  layer.angle = 8.0f;
  layer.lifetime = { 1.7f, 1.9f };
  layer.speed = { 8.0f, 10.0f };
  layer.size = { 0.15f, 0.25f };
  layer.colorOverLife = {
    colorKey(0.0f, 0.45f, 0.7f, 1.0f, 0.0f),
    colorKey(0.05f, 0.45f, 0.7f, 1.0f, 0.85f),
    colorKey(0.9f, 0.5f, 0.75f, 1.0f, 0.7f),
    colorKey(1.0f, 0.6f, 0.8f, 1.0f, 0.0f)
  };
  layer.gravity = 0.2f;
  layer.facing = ParticleFacing::velocity;
  return layer;
}

ParticleLayer fountainMist()
{
  ParticleLayer layer;
  layer.name = "Mist";
  layer.maxParticles = 60;
  layer.duration = 1.0f;
  layer.rate = 20.0f;
  layer.shape = ParticleShape::cone;
  layer.radius = 0.4f;
  layer.angle = 30.0f;
  layer.lifetime = { 1.0f, 1.6f };
  layer.speed = { 1.0f, 3.0f };
  layer.size = { 0.5f, 0.9f };
  layer.sizeOverLife = { { 0.0f, 0.5f }, { 1.0f, 1.6f } };
  layer.colorOverLife = fadedColor(0.8f, 0.9f, 1.0f, 0.25f, 0.2f, 0.5f);
  layer.gravity = 0.05f;
  layer.drag = 0.5f;
  return layer;
}

ParticleLayer rainDrops()
{
  ParticleLayer layer;
  layer.name = "Drops";
  layer.maxParticles = 300;
  layer.duration = 1.0f;
  layer.rate = 200.0f;
  layer.shape = ParticleShape::box;
  layer.boxExtents = glm::vec3(7.0f, 0.1f, 7.0f);
  layer.lifetime = { 0.5f, 0.6f };
  layer.speed = { 0.0f, 0.0f };
  layer.size = { 0.12f, 0.16f };
  layer.colorOverLife = {
    colorKey(0.0f, 0.65f, 0.75f, 1.0f, 0.0f),
    colorKey(0.1f, 0.65f, 0.75f, 1.0f, 0.65f),
    colorKey(0.9f, 0.65f, 0.75f, 1.0f, 0.65f),
    colorKey(1.0f, 0.65f, 0.75f, 1.0f, 0.0f)
  };
  layer.drag = 4.0f;
  layer.constantForce = glm::vec3(0.0f, -90.0f, 0.0f);
  layer.facing = ParticleFacing::velocity;
  return layer;
}

ParticleLayer confettiLayer(const std::string& name, const glm::vec3& color, const float burstTime)
{
  ParticleLayer layer;
  layer.name = name;
  layer.maxParticles = 120;
  layer.duration = 2.5f;
  layer.rate = 0.0f;
  layer.bursts = { { burstTime, 18 } };
  layer.shape = ParticleShape::cone;
  layer.radius = 0.2f;
  layer.angle = 30.0f;
  layer.lifetime = { 2.5f, 3.5f };
  layer.speed = { 7.0f, 11.0f };
  layer.size = { 0.1f, 0.18f };
  layer.rotation = { 0.0f, 360.0f };
  layer.angularVelocity = { -540.0f, 540.0f };
  layer.colorOverLife = {
    colorKey(0.0f, color.r, color.g, color.b, 1.0f),
    colorKey(0.8f, color.r, color.g, color.b, 1.0f),
    colorKey(1.0f, color.r, color.g, color.b, 0.0f)
  };
  layer.gravity = 0.1f;
  layer.drag = 1.2f;
  layer.noiseStrength = 2.0f;
  layer.noiseFrequency = 1.5f;
  return layer;
}

// A shell of sparks that turns with its object, since a local-space particle keeps its place in the emitter.
ParticleLayer portalShell(const std::string& name, const glm::vec3& color)
{
  ParticleLayer layer;
  layer.name = name;
  layer.maxParticles = 300;
  layer.duration = 1.0f;
  layer.rate = 70.0f;
  layer.shape = ParticleShape::sphere;
  layer.radius = 1.2f;
  layer.emitFromSurface = true;
  layer.lifetime = { 0.9f, 1.5f };
  layer.speed = { 0.1f, 0.5f };
  layer.size = { 0.18f, 0.3f };
  layer.colorOverLife = fadedColor(color.r, color.g, color.b, 0.9f, 0.2f, 0.7f);
  layer.noiseStrength = 1.0f;
  layer.noiseFrequency = 1.2f;
  layer.space = ParticleSpace::local;
  return layer;
}

ParticleLayer dustBurst()
{
  ParticleLayer layer;
  layer.name = "Dust";
  layer.maxParticles = 60;
  layer.duration = 1.5f;
  layer.rate = 0.0f;
  layer.bursts = { { 0.0f, 7 } };
  layer.shape = ParticleShape::cone;
  layer.radius = 0.4f;
  layer.angle = 70.0f;
  layer.lifetime = { 0.8f, 1.3f };
  layer.speed = { 0.8f, 2.0f };
  layer.size = { 0.4f, 0.7f };
  layer.sizeOverLife = { { 0.0f, 0.5f }, { 1.0f, 1.8f } };
  layer.rotation = { 0.0f, 360.0f };
  layer.angularVelocity = { -45.0f, 45.0f };
  layer.colorOverLife = {
    colorKey(0.0f, 0.62f, 0.5f, 0.36f, 0.0f),
    colorKey(0.1f, 0.62f, 0.5f, 0.36f, 0.45f),
    colorKey(1.0f, 0.62f, 0.5f, 0.36f, 0.0f)
  };
  layer.drag = 1.5f;
  layer.noiseStrength = 0.4f;
  layer.noiseFrequency = 1.0f;
  return layer;
}

}

json particleEffectAssets()
{
  return json::array({
    effectAsset("Fire", fireEffect, { flames(), embers() }),
    effectAsset("Smoke", smokeEffect, { smoke() }),
    effectAsset("Sparks", sparksEffect, { sparks() }),
    effectAsset("Debris", debrisEffect, { debris() }),
    effectAsset("Torch", torchEffect, { torchFlame(), torchGlints() }),
    effectAsset("Billowing Smoke", billowingSmokeEffect, { billowingSmoke() }),
    effectAsset("Magic Twinkles", magicTwinklesEffect, {
      twinkles("Gold", { 1.0f, 0.82f, 0.25f }, 1.5f, false, 8.0f, { 0.35f, 0.6f }, { 0.05f, 0.3f }),
      twinkles("Cyan", { 0.3f, 0.9f, 1.0f }, 1.5f, false, 8.0f, { 0.35f, 0.6f }, { 0.05f, 0.3f }),
      twinkles("Pink", { 1.0f, 0.45f, 0.85f }, 1.5f, false, 8.0f, { 0.35f, 0.6f }, { 0.05f, 0.3f }),
      twinkleGlint(1.5f, false)
    }),
    effectAsset("Stardust", stardustEffect, {
      twinkles("Gold", { 1.0f, 0.82f, 0.25f }, 5.5f, true, 14.0f, { 0.6f, 1.0f }, { 0.1f, 0.4f }),
      twinkles("Cyan", { 0.3f, 0.9f, 1.0f }, 5.5f, true, 14.0f, { 0.6f, 1.0f }, { 0.1f, 0.4f }),
      twinkleGlint(5.5f, true)
    }),
    effectAsset("Falling Leaves", fallingLeavesEffect, {
      leaves("Orange", { 0.9f, 0.45f, 0.1f }),
      leaves("Red", { 0.75f, 0.2f, 0.08f }),
      leaves("Gold", { 0.9f, 0.75f, 0.15f })
    }),
    effectAsset("Snowfall", snowfallEffect, { snow() }),
    effectAsset("Bubbles", bubblesEffect, { risingBubbles() }),
    effectAsset("Blast", blastEffect, { shockwaveRing(), fireball(), sparkSpray() }),
    effectAsset("Fireflies", firefliesEffect, {
      firefliesLayer("Green", { 0.75f, 1.0f, 0.25f }, 4.0f),
      firefliesLayer("Yellow", { 1.0f, 0.9f, 0.3f }, 3.0f)
    }),
    effectAsset("Fountain", fountainEffect, { fountainJet(), fountainMist() }),
    effectAsset("Rain", rainEffect, { rainDrops() }),
    effectAsset("Confetti", confettiEffect, {
      confettiLayer("Red", { 1.0f, 0.2f, 0.2f }, 0.0f),
      confettiLayer("Green", { 0.2f, 0.85f, 0.3f }, 0.1f),
      confettiLayer("Blue", { 0.25f, 0.45f, 1.0f }, 0.2f),
      confettiLayer("Yellow", { 1.0f, 0.85f, 0.15f }, 0.3f),
      confettiLayer("Magenta", { 0.95f, 0.3f, 0.8f }, 0.4f)
    }),
    effectAsset("Portal Swirl", portalSwirlEffect, {
      portalShell("Purple", { 0.65f, 0.25f, 1.0f }),
      portalShell("Cyan", { 0.2f, 0.9f, 1.0f })
    }),
    effectAsset("Dust Puffs", dustPuffsEffect, { dustBurst() })
  });
}

}
