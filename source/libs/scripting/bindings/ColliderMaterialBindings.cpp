#include "ColliderBindings.h"
#include "BindingContext.h"
#include "ColliderLookup.h"
#include <assets/AssetRegistry.h>
#include <objects/components/collisions/Collider.h>
#include <uuid.h>
#include <string>

using colliderLookup::find;

const char* ColliderBindingsProvider::bindGetMaterial(const char* uuid)
{
  static thread_local std::string text;

  const auto collider = find(uuid);
  text = collider && !collider->getMaterial().is_nil() ? uuids::to_string(collider->getMaterial()) : "";

  return text.c_str();
}

bool ColliderBindingsProvider::bindSetMaterial(const char* uuid, const char* materialUUID)
{
  uuids::uuid objectUUID;
  const auto collider = find(uuid, &objectUUID);
  if (!collider || collider->isTerrain() || !materialUUID)
  {
    return false;
  }

  const std::string text(materialUUID);
  uuids::uuid material;

  if (!text.empty())
  {
    const auto parsed = uuids::uuid::from_string(text);
    if (!parsed)
    {
      return false;
    }

    const auto assets = BindingContext::getAssetRegistry();
    if (!parsed->is_nil() && (!assets || !assets->getByUUIDOfType(*parsed, AssetType::PhysicsMaterial)))
    {
      return false;
    }

    material = *parsed;
  }

  if (collider->getMaterial() != material)
  {
    collider->setMaterial(material);
    BindingContext::recordComponentEdit(objectUUID, collider);
  }

  return true;
}
