#include "ComponentSnapshot.h"
#include <objects/components/Component.h>
#include <objects/components/collisions/StaticMeshCollider.h>
#include <cstdint>

ComponentSnapshot::ComponentSnapshot(Component& component)
  : m_holdsStaticMesh(component.getSubType() == ComponentType::SubComponentType_staticMeshCollider)
{
  if (!m_holdsStaticMesh)
  {
    m_fields = component.serialize();
    return;
  }

  const auto& collider = static_cast<const StaticMeshCollider&>(component);
  m_mesh = collider.getMesh();
  m_fields = collider.serializeWithoutMesh();
  m_fields["mesh"] = reinterpret_cast<std::uintptr_t>(m_mesh.get());
}

bool isSentOnce(const Component& component)
{
  return component.getSubType() == ComponentType::SubComponentType_staticMeshCollider
         && static_cast<const StaticMeshCollider&>(component).getMesh() != nullptr;
}

nlohmann::json ComponentSnapshot::full() const
{
  nlohmann::json state = m_fields;
  if (m_holdsStaticMesh)
  {
    state["mesh"] = m_mesh ? m_mesh->encoded() : std::string{};
  }

  return state;
}
