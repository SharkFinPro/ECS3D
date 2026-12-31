#include "RenderSceneCache.h"
#include <objects/Object.h>
#include <objects/ObjectManager.h>

void RenderSceneCache::refresh(const ObjectManager& objectManager)
{
  const auto structureRevision = ObjectManager::structureRevision();
  const auto componentRevision = ObjectManager::componentRevision();

  if (m_objectManager == &objectManager && m_structureRevision == structureRevision &&
      m_componentRevision == componentRevision)
  {
    return;
  }

  rebuild(objectManager);

  m_objectManager = &objectManager;
  m_structureRevision = structureRevision;
  m_componentRevision = componentRevision;
}

const RenderSceneCache::Entry* RenderSceneCache::firstEnvironment() const
{
  return m_environment < 0 ? nullptr : &m_entries[static_cast<std::size_t>(m_environment)];
}

void RenderSceneCache::rebuild(const ObjectManager& objectManager)
{
  const auto& objects = objectManager.getAllObjects();

  m_entries.clear();
  m_entries.reserve(objects.size());
  m_listOrders.clear();
  m_listOrders.reserve(objects.size());
  m_ancestorTransforms.clear();
  m_lights.clear();
  m_particleEmitters.clear();
  m_terrains.clear();
  m_repeatedUuids.clear();
  m_environment = -1;

  for (const auto& object : objects)
  {
    const auto index = static_cast<uint32_t>(m_entries.size());
    const auto firstAncestor = static_cast<uint32_t>(m_ancestorTransforms.size());

    // Stops where Transform::getWorldUpdateID stops: at the first ancestor without a transform.
    for (auto ancestor = object->getParent(); ancestor; ancestor = ancestor->getParent())
    {
      const auto& components = ancestor->getComponents();
      const auto transformIt = components.find(ComponentType::transform);

      if (transformIt == components.end())
      {
        break;
      }

      m_ancestorTransforms.push_back(static_cast<const Transform*>(transformIt->second.get()));
    }

    const auto uuid = object->getUUID();
    const bool repeatsUuid = objectManager.getObjectByUUID(uuid) != object;

    m_entries.push_back({ object.get(), gatherRenderComponents(*object), uuid, repeatsUuid, firstAncestor,
                          static_cast<uint32_t>(m_ancestorTransforms.size()) - firstAncestor });
    const auto& entry = m_entries.back();
    m_listOrders.push_back(object->getListOrder());

    if (repeatsUuid)
    {
      m_repeatedUuids.push_back(index);
    }

    if (entry.components.lightRenderer)
    {
      m_lights.push_back(index);
    }

    if (entry.components.particleEmitter)
    {
      m_particleEmitters.push_back(index);
    }

    if (entry.components.terrain)
    {
      m_terrains.push_back(index);
    }

    if (entry.components.environment && m_environment < 0)
    {
      m_environment = index;
    }
  }

  ++m_rebuildCount;
}
