#ifndef MESHCONTACT_H
#define MESHCONTACT_H

#include "NarrowPhase.h"
#include <glm/vec3.hpp>
#include <cstddef>
#include <optional>
#include <vector>

class Collider;
class StaticMeshCollider;

namespace collisions {
  inline constexpr size_t maxMeshManifolds = 8;

  // Contacts of collider against the mesh's front faces, each from collider's point of view, one per direction, at
  // most maxMeshManifolds of them in an order that follows their directions. sweep is collider's displacement over
  // the coming tick (zero for "as it stands"). Empty when apart, when the mesh is empty or flattened, and for a
  // collider that cannot collide with a mesh.
  //
  // Every face (TriangleMesh::faces) the collider could reach by moving as far as the sweep, in any direction, gives
  // its own distance and direction, so a surface the body only meets after another has turned it is already there. A
  // face only pushes a collider whose reference point, which is inside it, is in front of the face or came through it
  // in this move. Where two faces meet concave or turned by less than 5 degrees in world space, the normal is a face's
  // own, so sliding over the seam does not catch. Open and sharper edges give the edge's normal. The points are on the
  // collider's surface.
  //
  // Reads the collider's world shape as findTerrainContacts does, so a caller on several threads must warm the
  // collider first. The mesh is taken where it was last placed (getPlacedMatrix) and is only read.
  [[nodiscard]] std::vector<Contact> findMeshContacts(Collider& collider, StaticMeshCollider& mesh,
                                                      const glm::vec3& sweep);

  // Whether collider overlaps a front face now.
  [[nodiscard]] bool intersectsMesh(Collider& collider, StaticMeshCollider& mesh);

  struct MeshProbe {
    bool touching = false;
    std::vector<Contact> contacts;
    // The work it took: faces of the mesh looked at, and how many of them gave a touch.
    size_t faces = 0;
    size_t touches = 0;
  };

  // How far from point along the unit direction the mesh's surface is, negative when it is behind, within a few units.
  [[nodiscard]] std::optional<float> distanceToMesh(StaticMeshCollider& mesh, const glm::vec3& point,
                                                    const glm::vec3& direction);

  // intersectsMesh and findMeshContacts in one. arrival is the move that brought collider where it is, which
  // findMeshContacts takes to be sweep: zero when sweep is only asked about.
  [[nodiscard]] MeshProbe probeMesh(Collider& collider, StaticMeshCollider& mesh, const glm::vec3& sweep,
                                    const glm::vec3& arrival);
}

#endif //MESHCONTACT_H
