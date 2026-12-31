#include "CollisionSystem.h"
#include "PhysicsSystem.h"
#include "collisions/MeshContact.h"
#include "collisions/TerrainContact.h"
#include "collisions/TerrainContactInternal.h"
#include <objects/Object.h>
#include <objects/components/collisions/StaticMeshCollider.h>
#include <objects/components/collisions/Terrain.h>
#include <terrain/TerrainSampling.h>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <algorithm>
#include <vector>

namespace {
  // On the tick a pair about to meet is solved, the narrow phase's points are still on the moving body, short of what
  // it lands on by the distance it has left. These move only the reported points, never the solver's.
  void moveOntoGround(glm::vec3& point, const glm::vec3& towardBody, Terrain& terrain)
  {
    const auto ground = collisions::detail::prepareGround(terrain);
    if (!ground)
    {
      return;
    }

    // The distance is clamped to the field's band, so a long gap takes several steps.
    constexpr int maxSteps = 8;
    constexpr float close = 0.01f;
    terrain::Sampler sampler(*ground->volume);
    for (int step = 0; step < maxSteps; ++step)
    {
      const float distance = sampler.metricDistance(ground->frame.toLocal(point));
      if (!(distance > close))
      {
        return;
      }

      point -= towardBody * distance;
    }
  }

  // moveOntoGround for a static mesh, along the normal to the nearest face on that line.
  void moveOntoMesh(glm::vec3& point, const glm::vec3& towardBody, StaticMeshCollider& mesh)
  {
    if (const auto gap = collisions::distanceToMesh(mesh, point, -towardBody))
    {
      point -= towardBody * *gap;
    }
  }

  // normal points from other toward collider. Only a bounce between two bodies is reported short of meeting, so the
  // two are met halfway.
  void moveOntoSurfaces(std::vector<glm::vec3>& points, const glm::vec3& normal, Collider& collider, Collider& other)
  {
    const float mine = glm::dot(collider.findFurthestPoint(-normal), normal);
    const float theirs = glm::dot(other.findFurthestPoint(normal), normal);
    if (!(mine > theirs))
    {
      return;
    }

    for (auto& point : points)
    {
      point += normal * ((mine + theirs) * 0.5f - glm::dot(point, normal));
    }
  }

  // Onto the static surface of the pair; towardBody points from it toward the other collider.
  void moveOntoStatic(std::vector<glm::vec3>& points, const glm::vec3& towardBody, Collider& surface)
  {
    for (auto& point : points)
    {
      if (surface.isTerrain())
      {
        moveOntoGround(point, towardBody, static_cast<Terrain&>(surface));
      }
      else
      {
        moveOntoMesh(point, towardBody, static_cast<StaticMeshCollider&>(surface));
      }
    }
  }

  void correctPoints(std::vector<glm::vec3>& points, const glm::vec3& normal, Collider& a, Collider& b)
  {
    if (a.isStaticSurface())
    {
      moveOntoStatic(points, -normal, a);
    }
    else if (b.isStaticSurface())
    {
      moveOntoStatic(points, normal, b);
    }
    else
    {
      moveOntoSurfaces(points, normal, a, b);
    }
  }

  // Weighted by the load on each, or plain when none carries any.
  glm::vec3 averagePoint(const std::vector<glm::vec3>& points, const std::vector<float>& loads)
  {
    glm::vec3 weighted(0);
    glm::vec3 plain(0);
    float total = 0.0f;
    for (size_t i = 0; i < points.size(); ++i)
    {
      weighted += points[i] * loads[i];
      plain += points[i];
      total += loads[i];
    }

    return total > 0.0f ? weighted / total : plain / static_cast<float>(points.size());
  }

  // Adds one manifold's points, moved onto the surfaces along its own normal, and the load on each.
  void addPoints(const ContactSolver::CachedContact& cached, const float side, Collider& a, Collider& b,
                 std::vector<glm::vec3>& points, std::vector<float>& loads)
  {
    std::vector<glm::vec3> found;
    for (size_t i = 0; i < cached.pointCount; ++i)
    {
      found.push_back(cached.points[i].position);
      loads.push_back(cached.points[i].normalImpulse + cached.points[i].bounceImpulse);
    }

    correctPoints(found, cached.normal * side, a, b);
    points.insert(points.end(), found.begin(), found.end());
  }

  float sideOf(const ContactSolver::CachedContact& cached, const CollisionPair& pair)
  {
    return cached.first == pair.colliderA ? 1.0f : -1.0f;
  }
}

std::array<const ContactSolver::CachedContact*, collisions::maxSurfaceManifolds>
CollisionSystem::manifoldsOf(const CollisionPair& pair) const
{
  std::array<const ContactSolver::CachedContact*, collisions::maxSurfaceManifolds> manifolds{};
  for (uint32_t subIndex = 0; subIndex < collisions::maxSurfaceManifolds; ++subIndex)
  {
    const auto found = m_contactCache.find(ContactSolver::keyOf(pair.colliderA, pair.colliderB, subIndex));
    if (found != m_contactCache.end())
    {
      manifolds[subIndex] = &found->second;
    }
  }

  return manifolds;
}

CollisionSystem::ContactSums CollisionSystem::sumsOf(const CollisionPair& pair) const
{
  ContactSums sums{ pair };
  for (const auto* cached : manifoldsOf(pair))
  {
    if (!cached)
    {
      continue;
    }

    const float side = sideOf(*cached, pair);
    const auto normal = cached->normal * side;
    if (!sums.measured)
    {
      sums.firstNormal = normal;
      sums.measured = true;
    }

    sums.closingSpeed = std::max(sums.closingSpeed, cached->closingSpeed);
    for (size_t i = 0; i < cached->pointCount; ++i)
    {
      const auto& point = cached->points[i];
      const float pushed = point.normalImpulse + point.bounceImpulse;
      sums.impulse += normal * pushed + point.frictionImpulse * side;
      sums.weightedNormal += normal * pushed;
      sums.load += pushed;
      sums.bounced = sums.bounced || point.bounceImpulse > 0.0f;
    }
  }

  return sums;
}

CollisionSystem::ContactSums CollisionSystem::wholeSumsOf(const CollisionPair& pair) const
{
  auto sums = sumsOf(pair);

  const auto earlier = std::ranges::lower_bound(m_carried, pair, {}, &ContactSums::pair);
  if (earlier != m_carried.end() && earlier->pair == pair)
  {
    sums.closingSpeed = std::max(sums.closingSpeed, earlier->closingSpeed);
    sums.impulse += earlier->impulse;
    sums.weightedNormal += earlier->weightedNormal;
    sums.load += earlier->load;
  }

  return sums;
}

std::optional<CollisionContact> CollisionSystem::contactOf(const CollisionPair& pair) const
{
  if (pair.trigger || !pair.colliderA || !pair.colliderB || !(m_dt > 0.0f))
  {
    return std::nullopt;
  }

  const auto sums = wholeSumsOf(pair);
  if (!sums.measured)
  {
    return std::nullopt;
  }

  CollisionContact contact;
  std::vector<float> loads;
  // findFurthestPoint is not const only because it is virtual and caches.
  for (const auto* cached : manifoldsOf(pair))
  {
    if (cached)
    {
      addPoints(*cached, sideOf(*cached, pair), const_cast<Collider&>(*pair.colliderA),
                const_cast<Collider&>(*pair.colliderB), contact.points, loads);
    }
  }

  contact.point = averagePoint(contact.points, loads);
  const float length = glm::length(sums.weightedNormal);
  contact.normal = length > 1e-6f * sums.load ? sums.weightedNormal / length : sums.firstNormal;

  const float toUnits = 1.0f / (PhysicsSystem::unitsPerMeter * m_dt);
  contact.relativeSpeed = sums.closingSpeed * toUnits;
  contact.impulse = sums.impulse * toUnits;

  return contact;
}
