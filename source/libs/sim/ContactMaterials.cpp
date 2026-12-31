#include "ContactMaterials.h"
#include <Log.h>
#include <objects/components/collisions/Collider.h>
#include <string>
#include <utility>

void ContactMaterials::setSources(std::shared_ptr<const PhysicsMaterialTable> table)
{
  m_table = std::move(table);
}

const PhysicsMaterial* ContactMaterials::resolve(const Collider& collider)
{
  return m_table ? find(collider.getMaterial()) : nullptr;
}

const PhysicsMaterial* ContactMaterials::find(const uuids::uuid& uuid)
{
  if (uuid.is_nil())
  {
    return nullptr;
  }

  const auto* material = m_table->find(uuid);
  if (!material && m_reportedMissing.insert(uuid).second)
  {
    Log::warn(LogCategory::physics, "No physics material has the uuid " + uuids::to_string(uuid) +
                                      "; what names it behaves as if it had none.");
  }

  return material;
}

void ContactMaterials::reset()
{
  m_reportedMissing.clear();
}
