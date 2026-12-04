#ifndef TERRAINCONTACTINTERNAL_H
#define TERRAINCONTACTINTERNAL_H

#include "NarrowPhase.h"
#include "TerrainContact.h"
#include "terrain/TerrainTypes.h"
#include <glm/gtc/quaternion.hpp>
#include <glm/vec3.hpp>
#include <cstddef>
#include <limits>
#include <memory>
#include <optional>
#include <vector>

class Collider;
class CylinderCollider;
class Terrain;
struct CylinderSupport;

namespace terrain {
  class Sampler;
  class TerrainVolume;
}

// What the sphere and capsule path in TerrainContact.cpp and the polytope path in TerrainPolytopeContact.cpp share;
// not part of the terrain contact interface. A cylinder takes the polytope path with its own query points
// (TerrainCylinderContact.cpp).
namespace collisions::detail {
  struct TerrainFrame {
    glm::vec3 origin;
    glm::quat rotation;
    glm::quat inverse;

    [[nodiscard]] glm::vec3 toLocal(const glm::vec3& world) const
    {
      return inverse * (world - origin);
    }

    [[nodiscard]] glm::vec3 pointToWorld(const glm::vec3& local) const
    {
      return origin + rotation * local;
    }
  };

  struct TerrainGround {
    std::shared_ptr<const terrain::TerrainVolume> volume;
    TerrainFrame frame;
  };

  // Terrain-local.
  struct TerrainSurface {
    glm::vec3 point;
    glm::vec3 normal;
    float gradientLength;
  };

  // World space; distance is how far the collider's surface is from the ground along normal (negative inside).
  struct TerrainCandidate {
    glm::vec3 point;
    glm::vec3 normal;
    float distance;
  };

  using TerrainCluster = std::vector<TerrainCandidate>;

  // The terrain's volume and placement, or nothing when its collision is off or it has no volume or transform.
  [[nodiscard]] std::optional<TerrainGround> prepareGround(Terrain& terrain);

  // The samples of the terrain-local box that the world-space box from low to high, grown by reach, can read.
  // Nothing when the box is not finite.
  [[nodiscard]] std::optional<terrain::SampleBox> reachableSamples(const TerrainGround& ground, const glm::vec3& low,
                                                                   const glm::vec3& high, float reach);

  // Whether any chunk holding ground lies within reach of the world-space box from low to high.
  [[nodiscard]] bool reachesGround(const TerrainGround& ground, const glm::vec3& low, const glm::vec3& high,
                                   float reach);

  [[nodiscard]] std::optional<TerrainSurface> findSurface(terrain::Sampler& sampler, const glm::vec3& from);

  // centerDistance is the raw field distance at center, in local units.
  [[nodiscard]] TerrainCandidate measureCandidate(const TerrainFrame& frame, const TerrainSurface& surface,
                                                  const glm::vec3& center, float centerDistance, float radius);

  [[nodiscard]] bool reachesAlong(const TerrainCandidate& candidate, const glm::vec3& sweep);

  // The raw distance, in voxels, at or below which a point reads saturated inside the ground.
  inline constexpr float deepVoxels = 3.9f;

  // The raw field distance to give measureCandidate for a point found by findDeepSurface, whose own reading is
  // saturated and so says nothing about how deep it is.
  inline constexpr float unknownDepth = std::numeric_limits<float>::lowest();

  // The terrain-local direction a point deeper than the band steps along to leave the ground: against sweep, or up
  // when there is none.
  [[nodiscard]] glm::vec3 stepBackDirection(const TerrainFrame& frame, const glm::vec3& sweep);

  // The surface found by stepping from, a point that reads deeper than the band, a voxel at a time along backward
  // until the field has a gradient again, or leaves the ground (a reading at or above zero, which is also what an
  // absent chunk gives), where the zero crossing is bisected. Nothing when rawDistance, the field distance at from in
  // local units, is not that deep, or no surface lies within 64 voxels.
  [[nodiscard]] std::optional<TerrainSurface> findDeepSurface(terrain::Sampler& sampler, const glm::vec3& from,
                                                              const glm::vec3& backward, float voxelSize,
                                                              float rawDistance);

  // How far along sweep, as a fraction, a sphere at center first comes within the contact margin of the ground,
  // found by sphere tracing. Nothing when sweep is no longer than a voxel, or the sphere never gets there. When the
  // step cap runs out first, the fraction travelled so far.
  [[nodiscard]] std::optional<float> reachAlongSweep(terrain::Sampler& sampler, const TerrainFrame& frame,
                                                     const glm::vec3& center, float radius, const glm::vec3& sweep,
                                                     float voxelSize);

  // Drops the members of cluster more than slack further from the ground than its nearest one: with a long sweep
  // behind them they all reach, but only the leading ones are about to touch.
  void trimToNearest(TerrainCluster& cluster, float slack);

  // Re-expresses a contact found with the collider carried fraction of sweep along and asked for with what was left
  // of it, relative to where the collider really is. depth() is unchanged: the gap closed before the contact moves
  // from the overlap into advance, so the solver lets the collider travel to the surface and no further. The
  // points move back by the distance travelled, which keeps their arms about the collider's center.
  void shiftTracedContact(Contact& contact, const glm::vec3& sweep, float fraction);

  [[nodiscard]] std::vector<TerrainCluster> clusterByWall(std::vector<TerrainCandidate> candidates);

  // The cluster's deepest point, or up to maxPoints of them spread apart.
  [[nodiscard]] Contact makeTerrainContact(const TerrainCluster& cluster, size_t maxPoints, const glm::vec3& sweep);

  inline constexpr size_t maxTerrainQueryPoints = 512;

  // A box, convex hull or cylinder.
  [[nodiscard]] bool isPolytopeCollider(const Collider& collider);

  [[nodiscard]] std::vector<Contact> findPolytopeTerrainContacts(Collider& collider, Terrain& terrain,
                                                                 const glm::vec3& sweep);

  [[nodiscard]] bool polytopeIntersectsTerrain(Collider& collider, Terrain& terrain);

  [[nodiscard]] TerrainProbe probePolytopeTerrain(Collider& collider, Terrain& terrain, const glm::vec3& sweep);

  // The world-space points a box, convex hull or cylinder is tested at. A box or hull's are every vertex, then
  // points along its edges and over its faces no more than a voxel apart, thinned to maxTerrainQueryPoints except
  // for the vertices.
  // offset is where the collider is taken to stand, relative to where it is, for ranking the edges and faces.
  [[nodiscard]] std::vector<glm::vec3> polytopeQueryPoints(Collider& collider, const TerrainGround& ground,
                                                           terrain::Sampler& sampler,
                                                           const glm::vec3& offset = glm::vec3(0));

  // The points on a cylinder's own surface, found taking it to stand offset from where it is: the line along its
  // side that is lowest into the ground, no more than a voxel apart and ending on its rims, and, when it stands
  // flat on a cap, that cap's center and rings out to its rim. The line runs where the ground's normal under the
  // cylinder's lowest point puts it, so a cylinder rolling on smooth ground is measured at its exact lowest line.
  [[nodiscard]] std::vector<glm::vec3> cylinderQueryPoints(CylinderCollider& cylinder, const TerrainGround& ground,
                                                           terrain::Sampler& sampler, const glm::vec3& offset);

  // Points round both rims, for tracing a cylinder's sweep.
  [[nodiscard]] std::vector<glm::vec3> cylinderRimPoints(CylinderCollider& cylinder);

  // Whether a cap pushed into the ground along down is flush enough for all of it to be within the contact margin.
  [[nodiscard]] bool cylinderStandsOnCap(const CylinderSupport& support, const glm::vec3& down);

  // How many points a cylinder's contact keeps: four across a cap it stands on, otherwise the two ends of its
  // lowest line, as a capsule lying on the ground rests on both.
  [[nodiscard]] size_t cylinderManifoldPoints(CylinderCollider& cylinder, const glm::vec3& normal);
}

#endif //TERRAINCONTACTINTERNAL_H
