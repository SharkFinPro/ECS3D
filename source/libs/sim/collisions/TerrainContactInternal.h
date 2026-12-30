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

namespace terrain {
  class Sampler;
  class TerrainVolume;
}

// What the sphere and capsule path in TerrainContact.cpp and the polytope path in TerrainPolytopeContact.cpp share;
// not part of the terrain contact interface. The polytope path serves boxes, convex hulls and cylinders, a cylinder
// with its own query points (TerrainCylinderContact.cpp).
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
  // source is which line of a cylinder the point is on, zero for its lowest line and cap; cap is set for the cap's.
  struct TerrainCandidate {
    glm::vec3 point;
    glm::vec3 normal;
    float distance;
    size_t source = 0;
    bool cap = false;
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

  // How far along sweep, as a fraction, a sphere at center first comes within the contact margin of ground it runs
  // into, found by sphere tracing. Ground it runs along or away from is passed, which sets passed. Nothing when sweep
  // is no longer than a voxel, or the sphere never gets there. When the step cap runs out first, the fraction
  // travelled so far.
  [[nodiscard]] std::optional<float> reachAlongSweep(terrain::Sampler& sampler, const TerrainFrame& frame,
                                                     const glm::vec3& center, float radius, const glm::vec3& sweep,
                                                     float voxelSize, bool& passed);

  // Where to measure a shape that runs along ground, from the trace of the whole of it and of points within it. The
  // points' is taken, since the whole shape stops in the blurred corner at the foot of a wall, where the wall cannot
  // yet be told from the floor. A stop more than reach before theirs is something else in the way.
  [[nodiscard]] std::optional<float> firstMet(std::optional<float> whole, std::optional<float> points, float reach);

  // Adds the contacts found further along sweep to those found at its start, one for each wall the start does not
  // have. Those found ahead that face the sweep replace the start's that do. At most maxTerrainManifolds are kept.
  void addContactsAhead(std::vector<Contact>& contacts, const std::vector<Contact>& ahead, const glm::vec3& sweep);

  // Turns level the normals that face sweep and lean back past 45 degrees, when ground the shape touches and runs
  // along holds it up: where a floor meets a wall the field blurs the two, and such a normal would send a fast body
  // up and into it. They then act at center, since the measured points need not surround it and would tip the shape.
  void levelFootOfWall(std::vector<Contact>& contacts, const glm::vec3& sweep, const glm::vec3& center);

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

  // Whether the collider takes the sampled-surface path: a box, convex hull or cylinder.
  [[nodiscard]] bool isPolytopeCollider(const Collider& collider);

  // These three are findTerrainContacts, intersectsTerrain and probeTerrain for a box, convex hull or cylinder.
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

  // A cylinder's query points: the first lowest of them are the line along its side that is lowest into the ground
  // and, when onCap, the cap it stands on, from capBegin; the rest are further lines round its side. sources gives
  // each point's line, zero for all of the first group.
  struct CylinderPoints {
    std::vector<glm::vec3> points;
    std::vector<size_t> sources;
    size_t lowest = 0;
    size_t capBegin = 0;
    bool onCap = false;
  };

  // The points on a cylinder's own surface, found taking it to stand offset from where it is. The lowest line is
  // no more than a voxel between points and ends on the rims; it runs where the ground's normal under the cylinder's
  // lowest point puts it, so a cylinder rolling on smooth ground is measured at its exact lowest line. When it stands
  // flat on a cap, that cap's center and rings out to its rim follow. At least seven more lines round the side, and
  // so its rims, see a wall, ledge or valley beside it that the lowest line cannot; all together are kept to
  // maxTerrainQueryPoints by widening the spacing of the further lines.
  [[nodiscard]] CylinderPoints cylinderQueryPoints(CylinderCollider& cylinder, const TerrainGround& ground,
                                                   terrain::Sampler& sampler, const glm::vec3& offset);

  // Points round both rims, for tracing a cylinder's sweep.
  [[nodiscard]] std::vector<glm::vec3> cylinderRimPoints(CylinderCollider& cylinder);
}

#endif //TERRAINCONTACTINTERNAL_H
