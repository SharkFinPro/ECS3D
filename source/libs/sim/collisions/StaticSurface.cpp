#include "StaticSurface.h"
#include "MeshContact.h"
#include "TerrainContact.h"
#include <objects/components/collisions/Collider.h>
#include <objects/components/collisions/StaticMeshCollider.h>
#include <objects/components/collisions/Terrain.h>
#include <utility>

namespace collisions {
  std::vector<Contact> findSurfaceContacts(Collider& collider, Collider& surface, const glm::vec3& sweep)
  {
    if (surface.isTerrain())
    {
      return findTerrainContacts(collider, static_cast<Terrain&>(surface), sweep);
    }

    return findMeshContacts(collider, static_cast<StaticMeshCollider&>(surface), sweep);
  }

  SurfaceProbe probeSurface(Collider& collider, Collider& surface, const glm::vec3& sweep,
                            const glm::vec3& arrival)
  {
    if (surface.isTerrain())
    {
      auto probe = probeTerrain(collider, static_cast<Terrain&>(surface), sweep);

      return { probe.touching, std::move(probe.contacts) };
    }

    auto probe = probeMesh(collider, static_cast<StaticMeshCollider&>(surface), sweep, arrival);

    return { probe.touching, std::move(probe.contacts) };
  }

  bool intersectsSurface(Collider& collider, Collider& surface)
  {
    if (surface.isTerrain())
    {
      return intersectsTerrain(collider, static_cast<Terrain&>(surface));
    }

    return intersectsMesh(collider, static_cast<StaticMeshCollider&>(surface));
  }

  void warmSurface(Collider& surface)
  {
    if (!surface.isTerrain())
    {
      static_cast<void>(static_cast<StaticMeshCollider&>(surface).getWorldMatrix());
    }
  }
}
