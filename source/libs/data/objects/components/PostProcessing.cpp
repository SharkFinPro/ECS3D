#include "PostProcessing.h"
#include "ComponentFieldReader.h"
#include "FiniteCheck.h"
#include "WireTypes.h"
#include <glm/common.hpp>
#include <nlohmann/json.hpp>
#include <Protocol.h>
#include <algorithm>
#include <cstddef>
#include <limits>
#include <string>

namespace {
  constexpr const char* owner = "PostProcessing";

  [[nodiscard]] bool isToneMap(const postProcessing::ToneMap toneMap)
  {
    return static_cast<std::size_t>(toneMap) < postProcessing::toneMapNames.size();
  }

  void takeClamped(float& held, const float value, const float low, const float high)
  {
    // Before the clamp: nan compares false against both bounds, so std::clamp hands it straight back.
    if (finiteCheck::isFinite(value))
    {
      held = std::clamp(value, low, high);
    }
  }

  void readBoolField(const nlohmann::json& data, const char* key, bool& value)
  {
    value = componentField::readBool(owner, data, key).value_or(value);
  }

  void readFloatField(const Component& component, const nlohmann::json& data, const char* key, float& value)
  {
    value = componentField::readOptionalFloat(component, data, key, value).value_or(value);
  }

  void readPriority(const nlohmann::json& data, std::int32_t& priority)
  {
    if (const auto it = data.find("priority"); it != data.end() && it->is_number())
    {
      constexpr double lowest = std::numeric_limits<std::int32_t>::min();
      constexpr double highest = std::numeric_limits<std::int32_t>::max();

      priority = static_cast<std::int32_t>(std::clamp(it->get<double>(), lowest, highest));
    }
  }

  void readToneMap(const nlohmann::json& data, postProcessing::ToneMap& toneMap)
  {
    const auto it = data.find("toneMap");
    if (it == data.end())
    {
      return;
    }

    if (it->is_string())
    {
      const auto name = it->get<std::string>();

      for (std::size_t i = 0; i < postProcessing::toneMapNames.size(); ++i)
      {
        if (name == postProcessing::toneMapNames[i])
        {
          toneMap = static_cast<postProcessing::ToneMap>(i);
          return;
        }
      }
    }

    throw RefusedPayload("PostProcessing: unknown toneMap");
  }
}

PostProcessing::PostProcessing()
  : Component(ComponentType::postProcessing)
{
  loadVariable(m_effects);
}

PostEffects PostProcessing::getEffects() const
{
  return m_effects.get();
}

void PostProcessing::setEffects(const PostEffects& effects)
{
  PostEffects held = m_effects.get();

  held.isVolume = effects.isVolume;
  held.priority = effects.priority;
  held.autoExposure = effects.autoExposure;
  held.bloom = effects.bloom;

  if (isToneMap(effects.toneMap))
  {
    held.toneMap = effects.toneMap;
  }

  if (finiteCheck::isFinite(effects.volumeSize))
  {
    held.volumeSize = glm::clamp(effects.volumeSize, minVolumeSize, maxVolumeSize);
  }

  takeClamped(held.blendDistance, effects.blendDistance, minBlendDistance, maxBlendDistance);
  takeClamped(held.exposureEv, effects.exposureEv, postProcessing::minExposureEv, postProcessing::maxExposureEv);
  takeClamped(held.bloomIntensity, effects.bloomIntensity, postProcessing::minBloomIntensity,
              postProcessing::maxBloomIntensity);
  takeClamped(held.bloomThreshold, effects.bloomThreshold, postProcessing::minBloomThreshold,
              postProcessing::maxBloomThreshold);

  m_effects.set(held);
}

nlohmann::json PostProcessing::serialize()
{
  const PostEffects effects = m_effects.getInitialValue();

  return {
    { "type", "PostProcessing" },
    { "isVolume", effects.isVolume },
    { "volumeSize", { effects.volumeSize.x, effects.volumeSize.y, effects.volumeSize.z } },
    { "blendDistance", effects.blendDistance },
    { "priority", effects.priority },
    { "toneMap", postProcessing::toneMapNames[static_cast<std::size_t>(effects.toneMap)] },
    { "autoExposure", effects.autoExposure },
    { "exposureEv", effects.exposureEv },
    { "bloom", effects.bloom },
    { "bloomIntensity", effects.bloomIntensity },
    { "bloomThreshold", effects.bloomThreshold }
  };
}

void PostProcessing::loadFromJSON(const nlohmann::json& componentData)
{
  // Everything is parsed before anything is assigned, so a refused field leaves the component as it was.
  PostEffects effects = m_effects.get();

  readBoolField(componentData, "isVolume", effects.isVolume);

  if (const auto it = componentData.find("volumeSize"); it != componentData.end())
  {
    effects.volumeSize = componentField::readVec3(*this, *it, "volumeSize", effects.volumeSize,
                                                  componentField::NonNumber::skipped);
  }

  readFloatField(*this, componentData, "blendDistance", effects.blendDistance);
  readPriority(componentData, effects.priority);
  readToneMap(componentData, effects.toneMap);
  readBoolField(componentData, "autoExposure", effects.autoExposure);
  readFloatField(*this, componentData, "exposureEv", effects.exposureEv);
  readBoolField(componentData, "bloom", effects.bloom);
  readFloatField(*this, componentData, "bloomIntensity", effects.bloomIntensity);
  readFloatField(*this, componentData, "bloomThreshold", effects.bloomThreshold);

  setEffects(effects);
}

void PostProcessing::pack(net::Message& message) const
{
  message.write(ComponentType::postProcessing);

  const PostEffects effects = m_effects.get();

  message.write(effects.isVolume);
  message.write(effects.volumeSize);
  message.write(effects.blendDistance);
  message.write(effects.priority);
  message.write(effects.toneMap);
  message.write(effects.autoExposure);
  message.write(effects.exposureEv);
  message.write(effects.bloom);
  message.write(effects.bloomIntensity);
  message.write(effects.bloomThreshold);
}

void PostProcessing::unpack(net::MessageReader& messageReader)
{
  PostEffects effects;

  effects.isVolume = messageReader.read<bool>();
  effects.volumeSize = messageReader.read<glm::vec3>();
  effects.blendDistance = messageReader.read<float>();
  effects.priority = messageReader.read<std::int32_t>();
  effects.toneMap = messageReader.read<postProcessing::ToneMap>();
  effects.autoExposure = messageReader.read<bool>();
  effects.exposureEv = messageReader.read<float>();
  effects.bloom = messageReader.read<bool>();
  effects.bloomIntensity = messageReader.read<float>();
  effects.bloomThreshold = messageReader.read<float>();

  if (!isToneMap(effects.toneMap))
  {
    throw RefusedPayload("PostProcessing: unknown toneMap");
  }

  componentField::requireFinite(effects.volumeSize, "PostProcessing: volumeSize is not finite");
  componentField::requireFinite(effects.blendDistance, "PostProcessing: blendDistance is not finite");
  componentField::requireFinite(effects.exposureEv, "PostProcessing: exposureEv is not finite");
  componentField::requireFinite(effects.bloomIntensity, "PostProcessing: bloomIntensity is not finite");
  componentField::requireFinite(effects.bloomThreshold, "PostProcessing: bloomThreshold is not finite");

  setEffects(effects);
}
