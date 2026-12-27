#include "EnvironmentBindings.h"
#include "BindingContext.h"
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <objects/components/Component.h>
#include <objects/components/Environment.h>
#include <memory>
#include <string>
#include <uuid.h>

namespace {
  std::shared_ptr<Environment> find(const char* uuid, uuids::uuid* outObjectUUID = nullptr)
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

    const auto environment = object->getComponent<Environment>(ComponentType::environment);
    if (environment && outObjectUUID)
    {
      *outObjectUUID = parsed.value();
    }

    return environment;
  }

  bool getSky(const char* uuid, SkySettings* sky)
  {
    const auto environment = find(uuid);
    if (!environment || !sky)
    {
      return false;
    }

    *sky = environment->getSky();

    return true;
  }

  void setSky(const char* uuid, const SkySettings* sky)
  {
    uuids::uuid objectUUID;
    const auto environment = find(uuid, &objectUUID);
    if (!environment || !sky)
    {
      return;
    }

    const SkySettings before = environment->getSky();
    environment->setSky(*sky);

    if (environment->getSky() != before)
    {
      BindingContext::recordComponentEdit(objectUUID, environment);
    }
  }

  bool has(const char* uuid)
  {
    return find(uuid) != nullptr;
  }

  bool getFog(const char* uuid, FogSettings* fog)
  {
    const auto environment = find(uuid);
    if (!environment || !fog)
    {
      return false;
    }

    *fog = environment->getFog();

    return true;
  }

  void setFog(const char* uuid, const FogSettings* fog)
  {
    uuids::uuid objectUUID;
    const auto environment = find(uuid, &objectUUID);
    if (!environment || !fog)
    {
      return;
    }

    const FogSettings before = environment->getFog();
    environment->setFog(*fog);

    if (environment->getFog() != before)
    {
      BindingContext::recordComponentEdit(objectUUID, environment);
    }
  }
}

EnvironmentBindings EnvironmentBindingsProvider::getBindings()
{
  return EnvironmentBindings {
    .getSky = &getSky,
    .setSky = &setSky,
    .has = &has,
    .getFog = &getFog,
    .setFog = &setFog
  };
}
