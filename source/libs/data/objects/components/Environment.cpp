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

  void takeColor(glm::vec3& held, const glm::vec3& value)
  {
    if (finiteCheck::isFinite(value))
    {
      held = glm::clamp(value, Environment::minColor, Environment::maxColor);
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
}

SkySettings Environment::getSky() const
{
  return m_sky.get();
}

void Environment::setSky(const SkySettings& sky)
{
  SkySettings held = m_sky.get();

  takeColor(held.zenithColor, sky.zenithColor);
  takeColor(held.horizonColor, sky.horizonColor);
  takeColor(held.groundColor, sky.groundColor);
  takeClamped(held.horizonFalloff, sky.horizonFalloff, minHorizonFalloff, maxHorizonFalloff);

  if (finiteCheck::isFinite(sky.discDirection) &&
      glm::length(glm::dvec3(sky.discDirection)) >= shortestDiscDirection)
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

nlohmann::json Environment::serialize()
{
  const SkySettings sky = m_sky.getInitialValue();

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
    { "starDensity", sky.starDensity }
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

  setSky(sky);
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

  setSky(sky);
}
