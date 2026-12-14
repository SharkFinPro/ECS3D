#include "DefaultProjectParts.h"
#include <nlohmann/json.hpp>
#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <string>
#include <utility>

using nlohmann::json;

namespace defaultproject {

namespace {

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

json spinnerScript(const glm::vec3& axis, const float degreesPerSecond)
{
  return {
    { "type", "Script" },
    { "className", "Spinner" },
    { "fields", json::array({
      { { "name", "m_axis" }, { "type", "vector3" }, { "value", vec(axis) } },
      { { "name", "m_degreesPerSecond" }, { "type", "float" }, { "value", degreesPerSecond } }
    })}
  };
}

}

json emitterObject(const std::string& name, const glm::vec3& position, const std::string& effect)
{
  return makeObject(name, json::array({ transform(position), particleEmitter(effect) }));
}

json explosionObject(const std::string& name, const glm::vec3& position, const float fireEvery,
                     const std::string& effect)
{
  return makeObject(name, json::array({ transform(position) }), json::array({ explosionScript(fireEvery, effect) }));
}

json spinningEmitterObject(const std::string& name, const glm::vec3& position, const std::string& effect,
                           const glm::vec3& axis, const float degreesPerSecond)
{
  return makeObject(name, json::array({ transform(position), particleEmitter(effect) }),
                    json::array({ spinnerScript(axis, degreesPerSecond) }));
}

json pedestal(const std::string& name, const glm::vec3& center, const glm::vec3& halfExtents,
              const std::string& texture)
{
  auto object = rigidBlock(center, halfExtents);
  object["name"] = name;

  for (auto& component : object.at("components"))
  {
    if (component.at("type") == "ModelRenderer")
    {
      component["textureUUID"] = texture;
      component["specularMapUUID"] = whiteTexture;
    }
  }

  return object;
}

// The ground is a 60 x 60 slab with its top at y = 0. The campfire, chimney, spark fountain and blast pad stand in a
// row at z = 0. A row of small effects stands nearer the camera and the area effects stand behind, so one view holds
// every effect.
json buildParticlesScene()
{
  json objects = json::array({
    daySun(60.0f),
    rigidBlock({ 0.0f, -1.0f, 0.0f }, { 30.0f, 1.0f, 30.0f }),
    player({ 0.0f, 1.0f, 24.0f }, 0, glm::normalize(glm::vec3(0.0f, -0.1f, -1.0f))),
    rigidBlock({ -8.0f, 0.2f, 0.0f }, { 1.4f, 0.2f, 0.3f }),
    rigidBlock({ -8.0f, 0.6f, 0.0f }, { 0.3f, 0.2f, 1.4f }),
    emitterObject("Campfire", { -8.0f, 1.0f, 0.0f }, fireEffect),
    pointLight({ -8.0f, 2.5f, 0.0f }, { 1.0f, 0.5f, 0.15f }, 6.0f, 3.0f, 12.0f),
    rigidBlock({ -3.0f, 2.0f, 0.0f }, { 0.5f, 2.0f, 0.5f }),
    emitterObject("Chimney", { -3.0f, 4.2f, 0.0f }, smokeEffect),
    rigidBlock({ 2.0f, 0.3f, 0.0f }, { 0.7f, 0.3f, 0.7f }),
    emitterObject("Spark Fountain", { 2.0f, 0.7f, 0.0f }, sparksEffect),
    rigidBlock({ 8.0f, 0.2f, 0.0f }, { 3.0f, 0.2f, 3.0f }),
    explosionObject("Blast Pad", { 8.0f, 1.0f, 0.0f }, 3.0f, debrisEffect),
    block({ 6.2f, 0.9f, 1.5f }, glm::vec3(0.5f)),
    block({ 9.5f, 0.9f, -1.0f }, glm::vec3(0.5f)),
    sphere({ 8.0f, 0.9f, 2.0f }, glm::vec3(0.5f)),
    sphere({ 6.5f, 0.9f, -1.5f }, glm::vec3(0.5f))
  });

  const auto add = [&objects](json object)
  {
    objects.push_back(std::move(object));
  };

  add(pedestal("Torch Post", { -12.5f, 0.6f, 0.0f }, { 0.3f, 0.6f, 0.3f }, paletteOrangeTexture));
  add(emitterObject("Torch", { -12.5f, 1.25f, 0.0f }, torchEffect));
  add(emitterObject("Billowing Smoke", { 12.5f, 0.3f, 0.0f }, billowingSmokeEffect));

  add(emitterObject("Magic Twinkles", { -9.0f, 2.0f, 9.0f }, magicTwinklesEffect));
  add(emitterObject("Bubbles", { -6.0f, 0.3f, 9.0f }, bubblesEffect));
  add(pedestal("Fountain Basin", { -3.0f, 0.25f, 9.0f }, { 0.9f, 0.25f, 0.9f }, paletteBlueTexture));
  add(emitterObject("Fountain", { -3.0f, 0.55f, 9.0f }, fountainEffect));
  add(pedestal("Confetti Cannon", { 0.0f, 0.3f, 9.0f }, { 0.35f, 0.3f, 0.35f }, paletteRedTexture));
  add(emitterObject("Confetti", { 0.0f, 0.65f, 9.0f }, confettiEffect));
  add(emitterObject("Dust Puffs", { 3.0f, 0.2f, 9.0f }, dustPuffsEffect));
  add(pedestal("Portal Post", { 6.0f, 1.0f, 9.0f }, { 0.2f, 1.0f, 0.2f }, palettePurpleTexture));
  add(spinningEmitterObject("Portal Swirl", { 6.0f, 3.3f, 9.0f }, portalSwirlEffect,
                          glm::normalize(glm::vec3(0.3f, 1.0f, 0.2f)), 90.0f));
  add(emitterObject("Fireflies", { 9.0f, 1.5f, 9.0f }, firefliesEffect));

  add(explosionObject("Shockwave Pad", { 0.0f, 0.15f, -6.0f }, 4.0f, blastEffect));
  add(emitterObject("Falling Leaves", { -17.0f, 11.0f, -12.0f }, fallingLeavesEffect));
  add(emitterObject("Snowfall", { -7.0f, 8.0f, -12.0f }, snowfallEffect));
  add(emitterObject("Stardust", { 5.0f, 5.0f, -12.0f }, stardustEffect));
  add(emitterObject("Rain", { 15.0f, 7.0f, -12.0f }, rainEffect));

  return objects;
}

}
