#include "AudioListenerBindings.h"
#include "BindingContext.h"
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <objects/components/AudioListener.h>
#include <objects/components/Component.h>
#include <memory>
#include <string>
#include <uuid.h>

namespace {
  std::shared_ptr<AudioListener> find(const char* uuid, uuids::uuid* outObjectUUID = nullptr)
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

    const auto listener = object->getComponent<AudioListener>(ComponentType::audioListener);
    if (listener && outObjectUUID)
    {
      *outObjectUUID = parsed.value();
    }

    return listener;
  }

  bool getActive(const char* uuid)
  {
    const auto listener = find(uuid);
    return listener && listener->isActive();
  }

  void setActive(const char* uuid, const bool active)
  {
    uuids::uuid objectUUID;
    const auto listener = find(uuid, &objectUUID);
    if (!listener || listener->isActive() == active)
    {
      return;
    }

    listener->setActive(active);
    BindingContext::recordComponentEdit(objectUUID, listener);
  }

  bool has(const char* uuid)
  {
    return find(uuid) != nullptr;
  }
}

AudioListenerBindings AudioListenerBindingsProvider::getBindings()
{
  return AudioListenerBindings {
    .getActive = &getActive,
    .setActive = &setActive,
    .has = &has
  };
}
