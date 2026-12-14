#include "DefaultProjectParts.h"
#include <particles/ParticleEffect.h>
#include <nlohmann/json.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>
#include <string>
#include <utility>
#include <vector>

using nlohmann::json;

namespace defaultproject {

namespace {

ParticleColorKey colorKey(const float t, const float r, const float g, const float b, const float a)
{
  return { t, glm::vec4(r, g, b, a) };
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

json particleEmitter(const std::string& effect)
{
  return {
    { "type", "ParticleEmitter" },
    { "effect", effect },
    { "playOnStart", true },
    { "restartSequence", 0 },
    { "speed", 1.0f },
    { "destroyWhenFinished", false }
  };
}

json explosionScript(const float fireEvery, const std::string& effect)
{
  return {
    { "type", "Script" },
    { "className", "Explosion" },
    { "fields", json::array({
      { { "name", "m_fireEvery" }, { "type", "float" }, { "value", fireEvery } },
      { { "name", "m_strength" }, { "type", "float" }, { "value", 2.0 } },
      { { "name", "m_upwardBias" }, { "type", "float" }, { "value", 1.5 } },
      { { "name", "m_effect" }, { "type", "string" }, { "value", effect } }
    })}
  };
}

}

json particleEffectAssets()
{
  return json::array({
    effectAsset("Fire", fireEffect, { flames(), embers() }),
    effectAsset("Smoke", smokeEffect, { smoke() }),
    effectAsset("Sparks", sparksEffect, { sparks() }),
    effectAsset("Debris", debrisEffect, { debris() })
  });
}

json buildParticlesScene()
{
  json objects = json::array({
    daySun(60.0f),
    rigidBlock({ 0.0f, -1.0f, 0.0f }, { 30.0f, 1.0f, 30.0f }),
    player({ 0.0f, 1.0f, 16.0f }, 0, glm::vec3(0.0f, 0.0f, -1.0f)),
    rigidBlock({ -8.0f, 0.2f, 0.0f }, { 1.4f, 0.2f, 0.3f }),
    rigidBlock({ -8.0f, 0.6f, 0.0f }, { 0.3f, 0.2f, 1.4f }),
    makeObject("Campfire", json::array({ transform({ -8.0f, 1.0f, 0.0f }), particleEmitter(fireEffect) })),
    pointLight({ -8.0f, 2.5f, 0.0f }, { 1.0f, 0.5f, 0.15f }, 6.0f, 3.0f, 12.0f),
    rigidBlock({ -3.0f, 2.0f, 0.0f }, { 0.5f, 2.0f, 0.5f }),
    makeObject("Chimney", json::array({ transform({ -3.0f, 4.2f, 0.0f }), particleEmitter(smokeEffect) })),
    rigidBlock({ 2.0f, 0.3f, 0.0f }, { 0.7f, 0.3f, 0.7f }),
    makeObject("Spark Fountain", json::array({ transform({ 2.0f, 0.7f, 0.0f }), particleEmitter(sparksEffect) })),
    rigidBlock({ 8.0f, 0.2f, 0.0f }, { 3.0f, 0.2f, 3.0f }),
    makeObject("Blast Pad", json::array({ transform({ 8.0f, 1.0f, 0.0f }) }),
               json::array({ explosionScript(3.0f, debrisEffect) })),
    block({ 6.2f, 0.9f, 1.5f }, glm::vec3(0.5f)),
    block({ 9.5f, 0.9f, -1.0f }, glm::vec3(0.5f)),
    sphere({ 8.0f, 0.9f, 2.0f }, glm::vec3(0.5f)),
    sphere({ 6.5f, 0.9f, -1.5f }, glm::vec3(0.5f))
  });

  return objects;
}

}
