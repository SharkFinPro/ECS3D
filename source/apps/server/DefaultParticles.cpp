#include "DefaultProjectParts.h"
#include <nlohmann/json.hpp>
#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>
#include <glm/vec3.hpp>
#include <cmath>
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

json contactEffectScript(const std::string& effect)
{
  return {
    { "type", "Script" },
    { "className", "ContactEffect" },
    { "fields", json::array({
      { { "name", "m_effect" }, { "type", "string" }, { "value", effect } }
    })}
  };
}

json dropperScript(const std::string& prefab, const float interval, const int maxAlive)
{
  return {
    { "type", "Script" },
    { "className", "Spawner" },
    { "fields", json::array({
      { { "name", "m_prefab" }, { "type", "string" }, { "value", prefab } },
      { { "name", "m_interval" }, { "type", "float" }, { "value", interval } },
      { { "name", "m_maxAlive" }, { "type", "int" }, { "value", maxAlive } },
      { { "name", "m_offsetRadius" }, { "type", "float" }, { "value", 0.0f } },
      { { "name", "m_spawnOnStart" }, { "type", "bool" }, { "value", true } }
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

json withContactEffect(json object, const std::string& name, const std::string& effect)
{
  object["name"] = name;
  object.at("scripts").push_back(contactEffectScript(effect));

  return object;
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

namespace {

void addCenterRow(json& objects)
{
  objects.push_back(rigidBlock({ -8.0f, 0.2f, 0.0f }, { 1.4f, 0.2f, 0.3f }));
  objects.push_back(rigidBlock({ -8.0f, 0.6f, 0.0f }, { 0.3f, 0.2f, 1.4f }));
  objects.push_back(emitterObject("Campfire", { -8.0f, 1.0f, 0.0f }, fireEffect));
  objects.push_back(pointLight({ -8.0f, 2.5f, 0.0f }, { 1.0f, 0.5f, 0.15f }, 6.0f, 3.0f, 12.0f));
  objects.push_back(rigidBlock({ -3.0f, 2.0f, 0.0f }, { 0.5f, 2.0f, 0.5f }));
  objects.push_back(emitterObject("Chimney", { -3.0f, 4.2f, 0.0f }, smokeEffect));
  objects.push_back(rigidBlock({ 2.0f, 0.3f, 0.0f }, { 0.7f, 0.3f, 0.7f }));
  objects.push_back(emitterObject("Spark Fountain", { 2.0f, 0.7f, 0.0f }, sparksEffect));
  objects.push_back(rigidBlock({ 8.0f, 0.2f, 0.0f }, { 3.0f, 0.2f, 3.0f }));
  objects.push_back(explosionObject("Blast Pad", { 8.0f, 1.0f, 0.0f }, 3.0f, debrisEffect));
  objects.push_back(block({ 6.2f, 0.9f, 1.5f }, glm::vec3(0.5f)));
  objects.push_back(block({ 9.5f, 0.9f, -1.0f }, glm::vec3(0.5f)));
  objects.push_back(sphere({ 8.0f, 0.9f, 2.0f }, glm::vec3(0.5f)));
  objects.push_back(sphere({ 6.5f, 0.9f, -1.5f }, glm::vec3(0.5f)));
  objects.push_back(pedestal("Torch Post", { -12.5f, 0.6f, 0.0f }, { 0.3f, 0.6f, 0.3f }, paletteOrangeTexture));
  objects.push_back(emitterObject("Torch", { -12.5f, 1.25f, 0.0f }, torchEffect));
  objects.push_back(emitterObject("Billowing Smoke", { 12.5f, 0.3f, 0.0f }, billowingSmokeEffect));
}

void addNearRow(json& objects)
{
  objects.push_back(emitterObject("Magic Twinkles", { -9.0f, 2.0f, 9.0f }, magicTwinklesEffect));
  objects.push_back(emitterObject("Bubbles", { -6.0f, 0.3f, 9.0f }, bubblesEffect));
  objects.push_back(pedestal("Fountain Basin", { -3.0f, 0.25f, 9.0f }, { 0.9f, 0.25f, 0.9f }, paletteBlueTexture));
  objects.push_back(emitterObject("Fountain", { -3.0f, 0.55f, 9.0f }, fountainEffect));
  objects.push_back(pedestal("Confetti Cannon", { 0.0f, 0.3f, 9.0f }, { 0.35f, 0.3f, 0.35f }, paletteRedTexture));
  objects.push_back(emitterObject("Confetti", { 0.0f, 0.65f, 9.0f }, confettiEffect));
  objects.push_back(emitterObject("Dust Puffs", { 3.0f, 0.2f, 9.0f }, dustPuffsEffect));
  objects.push_back(pedestal("Portal Post", { 6.0f, 1.0f, 9.0f }, { 0.2f, 1.0f, 0.2f }, palettePurpleTexture));
  objects.push_back(spinningEmitterObject("Portal Swirl", { 6.0f, 3.3f, 9.0f }, portalSwirlEffect,
                                          glm::normalize(glm::vec3(0.3f, 1.0f, 0.2f)), 90.0f));
  objects.push_back(emitterObject("Fireflies", { 9.0f, 1.5f, 9.0f }, firefliesEffect));
}

void addBackRow(json& objects)
{
  objects.push_back(explosionObject("Shockwave Pad", { 0.0f, 0.15f, -6.0f }, 4.0f, blastEffect));
  objects.push_back(emitterObject("Falling Leaves", { -17.0f, 11.0f, -12.0f }, fallingLeavesEffect));
  objects.push_back(emitterObject("Snowfall", { -7.0f, 8.0f, -12.0f }, snowfallEffect));
  objects.push_back(emitterObject("Stardust", { 5.0f, 6.0f, -12.0f }, stardustEffect));
  objects.push_back(emitterObject("Rain", { 15.0f, 7.0f, -12.0f }, rainEffect));
}

// A ramp at the back left, tilted 35 degrees about z so its high end is the -x end and its low end rests on the ground.
// It is steeper than the 26.6 degrees at which a body with the prop friction of 0.5 starts to slide. A spawner above the
// high end drops a block every few seconds that slides across the view, leaving a trail of Kicked Dust on the slope.
void addDustSlide(json& objects)
{
  constexpr float tiltDegrees = 35.0f;
  constexpr float halfLength = 3.5f;
  constexpr float halfThickness = 0.2f;
  constexpr float centerX = -15.5f;
  constexpr float centerZ = -5.0f;
  constexpr float spawnerAlongSlope = 2.0f;
  const float tilt = glm::radians(tiltDegrees);
  const float centerY = halfLength * std::sin(tilt) + halfThickness * std::cos(tilt);

  objects.push_back(withContactEffect(rigidBlock({ centerX, centerY, centerZ }, { halfLength, halfThickness, 1.5f },
                                                 { 0.0f, 0.0f, -tiltDegrees }),
                                      "Dust Slide", kickedDustEffect));

  const float surfaceY = centerY + spawnerAlongSlope * std::tan(tilt) + halfThickness / std::cos(tilt);
  auto spawner = makeObject("Dust Slide Spawner",
                            json::array({ transform({ centerX - spawnerAlongSlope * std::cos(tilt), surfaceY + 2.0f,
                                                      centerZ }) }),
                            json::array({ dropperScript(blockPrefab, 3.0f, 3) }));
  objects.push_back(std::move(spawner));
}

}
// The ground is a 60 x 60 slab with its top at y = 0. The campfire, chimney, spark fountain and blast pad stand in a
// row at z = 0. A row of small effects stands nearer the camera and the area effects stand behind, so one view holds
// every effect.
json buildParticlesScene()
{
  json objects = json::array({
    daySun(60.0f),
    withContactEffect(rigidBlock({ 0.0f, -1.0f, 0.0f }, { 30.0f, 1.0f, 30.0f }), "Ground", kickedDustEffect),
    player({ 0.0f, 1.0f, 24.0f }, 0, glm::normalize(glm::vec3(0.0f, -0.1f, -1.0f)))
  });

  addCenterRow(objects);
  addNearRow(objects);
  addBackRow(objects);
  addDustSlide(objects);

  return objects;
}

}
