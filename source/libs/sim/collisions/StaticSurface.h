#ifndef STATICSURFACE_H
#define STATICSURFACE_H

#include "MeshContact.h"
#include "NarrowPhase.h"
#include "TerrainContact.h"
#include <glm/vec3.hpp>
#include <algorithm>
#include <cstddef>
#include <vector>

class Collider;

// What terrain and static meshes share: a collider whose isStaticSurface() is true, which the narrow phase answers
// with several contacts, each from the other collider's point of view.
namespace collisions {
  // The most contacts one surface gives one collider.
  inline constexpr size_t maxSurfaceManifolds = std::max(maxTerrainManifolds, maxMeshManifolds);

  struct SurfaceProbe {
    bool touching = false;
    std::vector<Contact> contacts;
  };

  // findTerrainContacts or findMeshContacts, by the surface's type.
  [[nodiscard]] std::vector<Contact> findSurfaceContacts(Collider& collider, Collider& surface, const glm::vec3& sweep);

  // arrival is probeMesh's.
  [[nodiscard]] SurfaceProbe probeSurface(Collider& collider, Collider& surface, const glm::vec3& sweep,
                                          const glm::vec3& arrival);

  [[nodiscard]] bool intersectsSurface(Collider& collider, Collider& surface);

  // Fills the surface's lazy caches, so the contact queries above only read it.
  void warmSurface(Collider& surface);
}

#endif //STATICSURFACE_H
