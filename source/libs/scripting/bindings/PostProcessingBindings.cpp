#include "PostProcessingBindings.h"
#include "BindingContext.h"
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <objects/components/Component.h>
#include <objects/components/PostProcessing.h>
#include <objects/components/PostProcessingRanges.h>
#include <glm/vec3.hpp>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <uuid.h>

namespace {
  std::shared_ptr<PostProcessing> componentOf(const char* uuid, uuids::uuid* outObjectUUID = nullptr)
  {
    const auto objectManager = BindingContext::getObjectManager();
    if (!objectManager || !uuid)
    {
      return nullptr;
    }

    const auto parsed = uuids::uuid::from_string(std::string(uuid));
    if (!parsed.has_value())
    {
      return nullptr;
    }

    const auto object = objectManager->getObjectByUUID(parsed.value());
    if (!object)
    {
      return nullptr;
    }

    const auto component = object->getComponent<PostProcessing>(ComponentType::postProcessing);
    if (component && outObjectUUID)
    {
      *outObjectUUID = parsed.value();
    }

    return component;
  }

  // Records an edit only when the component ends up holding something else: a refused or unchanged value does not.
  template <typename Change>
  void changeEffects(const char* uuid, const Change& change)
  {
    uuids::uuid objectUUID;
    const auto component = componentOf(uuid, &objectUUID);
    if (!component)
    {
      return;
    }

    const PostEffects before = component->getEffects();
    PostEffects wanted = before;
    change(wanted);
    component->setEffects(wanted);

    if (component->getEffects() != before)
    {
      BindingContext::recordComponentEdit(objectUUID, component);
    }
  }

  template <typename Value, Value PostEffects::* Field>
  Value fieldOf(const char* uuid)
  {
    const auto component = componentOf(uuid);
    return component ? component->getEffects().*Field : Value{};
  }

  template <typename Value, Value PostEffects::* Field>
  void setFieldOf(const char* uuid, const Value value)
  {
    changeEffects(uuid, [value](PostEffects& effects) { effects.*Field = value; });
  }

  void getVolumeSize(const char* uuid, float* x, float* y, float* z)
  {
    const auto component = componentOf(uuid);
    if (!component)
    {
      return;
    }

    const glm::vec3 volumeSize = component->getEffects().volumeSize;
    *x = volumeSize.x;
    *y = volumeSize.y;
    *z = volumeSize.z;
  }

  void setVolumeSize(const char* uuid, const float x, const float y, const float z)
  {
    changeEffects(uuid, [x, y, z](PostEffects& effects) { effects.volumeSize = { x, y, z }; });
  }

  int getToneMap(const char* uuid)
  {
    return static_cast<int>(fieldOf<postProcessing::ToneMap, &PostEffects::toneMap>(uuid));
  }

  void setToneMap(const char* uuid, const int toneMap)
  {
    // Checked before the cast, which would wrap a large number onto a real tone map.
    if (toneMap < 0 || static_cast<std::size_t>(toneMap) >= postProcessing::toneMapNames.size())
    {
      return;
    }

    setFieldOf<postProcessing::ToneMap, &PostEffects::toneMap>(uuid, static_cast<postProcessing::ToneMap>(toneMap));
  }

  bool has(const char* uuid)
  {
    return componentOf(uuid) != nullptr;
  }
}

PostProcessingBindings PostProcessingBindingsProvider::getBindings()
{
  return PostProcessingBindings {
    .getIsVolume = &fieldOf<bool, &PostEffects::isVolume>,
    .setIsVolume = &setFieldOf<bool, &PostEffects::isVolume>,
    .getVolumeSize = &getVolumeSize,
    .setVolumeSize = &setVolumeSize,
    .getBlendDistance = &fieldOf<float, &PostEffects::blendDistance>,
    .setBlendDistance = &setFieldOf<float, &PostEffects::blendDistance>,
    .getPriority = &fieldOf<std::int32_t, &PostEffects::priority>,
    .setPriority = &setFieldOf<std::int32_t, &PostEffects::priority>,
    .getToneMap = &getToneMap,
    .setToneMap = &setToneMap,
    .getAutoExposure = &fieldOf<bool, &PostEffects::autoExposure>,
    .setAutoExposure = &setFieldOf<bool, &PostEffects::autoExposure>,
    .getExposureEv = &fieldOf<float, &PostEffects::exposureEv>,
    .setExposureEv = &setFieldOf<float, &PostEffects::exposureEv>,
    .getBloom = &fieldOf<bool, &PostEffects::bloom>,
    .setBloom = &setFieldOf<bool, &PostEffects::bloom>,
    .getBloomIntensity = &fieldOf<float, &PostEffects::bloomIntensity>,
    .setBloomIntensity = &setFieldOf<float, &PostEffects::bloomIntensity>,
    .getBloomThreshold = &fieldOf<float, &PostEffects::bloomThreshold>,
    .setBloomThreshold = &setFieldOf<float, &PostEffects::bloomThreshold>,
    .has = &has
  };
}
