#include "Environment.h"
#include "ComponentFieldReader.h"
#include "FiniteCheck.h"
#include "WireTypes.h"
#include <glm/common.hpp>
#include <glm/ext/vector_double3.hpp>
#include <glm/geometric.hpp>
#include <nlohmann/json.hpp>
#include <Protocol.h>
#include <algorithm>

namespace {
  constexpr double shortestDiscDirection = 1e-6;

  void takeClamped(float& held, const float value, const float low, const float high)
  {
    // Before the clamp: nan compares false against both bounds, so std::clamp hands it straight back.
    if (finiteCheck::isFinite(value))
    {
      held = std::clamp(value, low, high);
    }
  }

  void takeColor(glm::vec3& held, const glm::vec3& value, const float low = Environment::minColor,
                 const float high = Environment::maxColor)
  {
    if (finiteCheck::isFinite(value))
    {
      held = glm::clamp(value, low, high);
    }
  }

  [[nodiscard]] nlohmann::json vec3Json(const glm::vec3& value)
  {
    return { value.x, value.y, value.z };
  }

  void readVec3Field(const Component& component, const nlohmann::json& data, const char* key, glm::vec3& value)
  {
    if (const auto it = data.find(key); it != data.end())
    {
      value = componentField::readVec3(component, *it, key, value, componentField::NonNumber::skipped);
    }
  }

  void readFloatField(const Component& component, const nlohmann::json& data, const char* key, float& value)
  {
    value = componentField::readOptionalFloat(component, data, key, value).value_or(value);
  }
}

Environment::Environment()
  : Component(ComponentType::environment)
{
  loadVariable(m_sky);
  loadVariable(m_fog);
}

SkySettings Environment::getSky() const
{
  return m_sky.get();
}

bool Environment::acceptsDiscDirection(const glm::vec3& direction)
{
  return finiteCheck::isFinite(direction) && glm::length(glm::dvec3(direction)) >= shortestDiscDirection;
}

void Environment::setSky(const SkySettings& sky)
{
  SkySettings held = m_sky.get();

  takeColor(held.zenithColor, sky.zenithColor);
  takeColor(held.horizonColor, sky.horizonColor);
  takeColor(held.groundColor, sky.groundColor);
  takeClamped(held.horizonFalloff, sky.horizonFalloff, minHorizonFalloff, maxHorizonFalloff);

  if (acceptsDiscDirection(sky.discDirection))
  {
    held.discDirection = sky.discDirection;
  }

  takeColor(held.discColor, sky.discColor);
  takeClamped(held.discRadius, sky.discRadius, minDiscRadius, maxDiscRadius);
  takeClamped(held.discGlow, sky.discGlow, minDiscGlow, maxDiscGlow);
  takeClamped(held.discGlowFalloff, sky.discGlowFalloff, minDiscGlowFalloff, maxDiscGlowFalloff);
  takeClamped(held.starIntensity, sky.starIntensity, minStarIntensity, maxStarIntensity);
  takeClamped(held.starDensity, sky.starDensity, minStarDensity, maxStarDensity);

  m_sky.set(held);
}

FogSettings Environment::getFog() const
{
  return m_fog.get();
}

void Environment::setFog(const FogSettings& fog)
{
  FogSettings held = m_fog.get();

  takeColor(held.color, fog.color, minFogColor, maxFogColor);
  takeClamped(held.density, fog.density, minFogDensity, maxFogDensity);
  takeClamped(held.heightFalloff, fog.heightFalloff, minFogHeightFalloff, maxFogHeightFalloff);
  takeClamped(held.baseHeight, fog.baseHeight, minFogBaseHeight, maxFogBaseHeight);
  takeClamped(held.anisotropy, fog.anisotropy, minFogAnisotropy, maxFogAnisotropy);
  takeClamped(held.maxDistance, fog.maxDistance, minFogDistance, maxFogDistance);
  takeClamped(held.ambientIntensity, fog.ambientIntensity, minFogAmbient, maxFogAmbient);

  m_fog.set(held);
}

nlohmann::json Environment::serialize()
{
  const SkySettings sky = m_sky.getInitialValue();
  const FogSettings fog = m_fog.getInitialValue();

  return {
    { "type", "Environment" },
    { "zenithColor", vec3Json(sky.zenithColor) },
    { "horizonColor", vec3Json(sky.horizonColor) },
    { "groundColor", vec3Json(sky.groundColor) },
    { "horizonFalloff", sky.horizonFalloff },
    { "discDirection", vec3Json(sky.discDirection) },
    { "discColor", vec3Json(sky.discColor) },
    { "discRadius", sky.discRadius },
    { "discGlow", sky.discGlow },
    { "discGlowFalloff", sky.discGlowFalloff },
    { "starIntensity", sky.starIntensity },
    { "starDensity", sky.starDensity },
    { "fogColor", vec3Json(fog.color) },
    { "fogDensity", fog.density },
    { "fogHeightFalloff", fog.heightFalloff },
    { "fogBaseHeight", fog.baseHeight },
    { "fogAnisotropy", fog.anisotropy },
    { "fogMaxDistance", fog.maxDistance },
    { "fogAmbient", fog.ambientIntensity }
  };
}

void Environment::loadFromJSON(const nlohmann::json& componentData)
{
  // Everything is parsed before anything is assigned, so a bad field leaves the component as it was.
  SkySettings sky = m_sky.get();

  readVec3Field(*this, componentData, "zenithColor", sky.zenithColor);
  readVec3Field(*this, componentData, "horizonColor", sky.horizonColor);
  readVec3Field(*this, componentData, "groundColor", sky.groundColor);
  readFloatField(*this, componentData, "horizonFalloff", sky.horizonFalloff);
  readVec3Field(*this, componentData, "discDirection", sky.discDirection);
  readVec3Field(*this, componentData, "discColor", sky.discColor);
  readFloatField(*this, componentData, "discRadius", sky.discRadius);
  readFloatField(*this, componentData, "discGlow", sky.discGlow);
  readFloatField(*this, componentData, "discGlowFalloff", sky.discGlowFalloff);
  readFloatField(*this, componentData, "starIntensity", sky.starIntensity);
  readFloatField(*this, componentData, "starDensity", sky.starDensity);

  FogSettings fog = m_fog.get();

  readVec3Field(*this, componentData, "fogColor", fog.color);
  readFloatField(*this, componentData, "fogDensity", fog.density);
  readFloatField(*this, componentData, "fogHeightFalloff", fog.heightFalloff);
  readFloatField(*this, componentData, "fogBaseHeight", fog.baseHeight);
  readFloatField(*this, componentData, "fogAnisotropy", fog.anisotropy);
  readFloatField(*this, componentData, "fogMaxDistance", fog.maxDistance);
  readFloatField(*this, componentData, "fogAmbient", fog.ambientIntensity);

  setSky(sky);
  setFog(fog);
}

void Environment::pack(net::Message& message) const
{
  message.write(ComponentType::environment);

  const SkySettings sky = m_sky.get();

  message.write(sky.zenithColor);
  message.write(sky.horizonColor);
  message.write(sky.groundColor);
  message.write(sky.horizonFalloff);
  message.write(sky.discDirection);
  message.write(sky.discColor);
  message.write(sky.discRadius);
  message.write(sky.discGlow);
  message.write(sky.discGlowFalloff);
  message.write(sky.starIntensity);
  message.write(sky.starDensity);

  const FogSettings fog = m_fog.get();

  message.write(fog.color);
  message.write(fog.density);
  message.write(fog.heightFalloff);
  message.write(fog.baseHeight);
  message.write(fog.anisotropy);
  message.write(fog.maxDistance);
  message.write(fog.ambientIntensity);
}

void Environment::unpack(net::MessageReader& messageReader)
{
  SkySettings sky;

  sky.zenithColor = messageReader.read<glm::vec3>();
  sky.horizonColor = messageReader.read<glm::vec3>();
  sky.groundColor = messageReader.read<glm::vec3>();
  sky.horizonFalloff = messageReader.read<float>();
  sky.discDirection = messageReader.read<glm::vec3>();
  sky.discColor = messageReader.read<glm::vec3>();
  sky.discRadius = messageReader.read<float>();
  sky.discGlow = messageReader.read<float>();
  sky.discGlowFalloff = messageReader.read<float>();
  sky.starIntensity = messageReader.read<float>();
  sky.starDensity = messageReader.read<float>();

  FogSettings fog;

  fog.color = messageReader.read<glm::vec3>();
  fog.density = messageReader.read<float>();
  fog.heightFalloff = messageReader.read<float>();
  fog.baseHeight = messageReader.read<float>();
  fog.anisotropy = messageReader.read<float>();
  fog.maxDistance = messageReader.read<float>();
  fog.ambientIntensity = messageReader.read<float>();

  componentField::requireFinite(sky.zenithColor, "Environment: zenithColor is not finite");
  componentField::requireFinite(sky.horizonColor, "Environment: horizonColor is not finite");
  componentField::requireFinite(sky.groundColor, "Environment: groundColor is not finite");
  componentField::requireFinite(sky.horizonFalloff, "Environment: horizonFalloff is not finite");
  componentField::requireFinite(sky.discDirection, "Environment: discDirection is not finite");
  componentField::requireFinite(sky.discColor, "Environment: discColor is not finite");
  componentField::requireFinite(sky.discRadius, "Environment: discRadius is not finite");
  componentField::requireFinite(sky.discGlow, "Environment: discGlow is not finite");
  componentField::requireFinite(sky.discGlowFalloff, "Environment: discGlowFalloff is not finite");
  componentField::requireFinite(sky.starIntensity, "Environment: starIntensity is not finite");
  componentField::requireFinite(sky.starDensity, "Environment: starDensity is not finite");
  componentField::requireFinite(fog.color, "Environment: fogColor is not finite");
  componentField::requireFinite(fog.density, "Environment: fogDensity is not finite");
  componentField::requireFinite(fog.heightFalloff, "Environment: fogHeightFalloff is not finite");
  componentField::requireFinite(fog.baseHeight, "Environment: fogBaseHeight is not finite");
  componentField::requireFinite(fog.anisotropy, "Environment: fogAnisotropy is not finite");
  componentField::requireFinite(fog.maxDistance, "Environment: fogMaxDistance is not finite");
  componentField::requireFinite(fog.ambientIntensity, "Environment: fogAmbient is not finite");

  setSky(sky);
  setFog(fog);
}
