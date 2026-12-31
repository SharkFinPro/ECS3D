#include "CollisionSystem.h"
#include "PhysicsSystem.h"
#include "collisions/TerrainContact.h"
#include "collisions/TerrainContactInternal.h"
#include <objects/Object.h>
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

  // normal points from other toward collider. A static side holds its surface; two bodies are met halfway.
  void moveOntoSurfaces(std::vector<glm::vec3>& points, const glm::vec3& normal, Collider& collider, Collider& other)
  {
    const float mine = glm::dot(collider.findFurthestPoint(-normal), normal);
    const float theirs = glm::dot(other.findFurthestPoint(normal), normal);
    if (!(mine > theirs))
    {
      return;
    }

    float target = (mine + theirs) * 0.5f;
    if (!PhysicsSystem::simulatedBodyOf(*collider.getOwner()))
    {
      target = mine;
    }
    else if (!PhysicsSystem::simulatedBodyOf(*other.getOwner()))
    {
      target = theirs;
    }

    for (auto& point : points)
    {
      point += normal * (target - glm::dot(point, normal));
    }
  }

  void correctPoints(std::vector<glm::vec3>& points, const glm::vec3& normal, Collider& a, Collider& b)
  {
    if (a.isTerrain() || b.isTerrain())
    {
      auto& terrain = static_cast<Terrain&>(a.isTerrain() ? a : b);
      for (auto& point : points)
      {
        moveOntoGround(point, a.isTerrain() ? -normal : normal, terrain);
      }

      return;
    }

    moveOntoSurfaces(points, normal, a, b);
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

  // The contact's sums over every manifold of the pair, seen from one collider's side.
  struct ContactSums {
    CollisionContact contact;
    // The load on each of contact.points.
    std::vector<float> loads;
    glm::vec3 weightedNormal{ 0 };
    glm::vec3 firstNormal{ 0 };
    float load = 0.0f;

    void add(const ContactSolver::CachedContact& cached, const float side)
    {
      const auto normal = cached.normal * side;
      if (contact.points.empty())
      {
        firstNormal = normal;
      }

      contact.relativeSpeed = std::max(contact.relativeSpeed, cached.closingSpeed);
      for (size_t i = 0; i < cached.pointCount; ++i)
      {
        const auto& point = cached.points[i];
        const float pushed = point.normalImpulse + point.bounceImpulse;
        contact.points.push_back(point.position);
        loads.push_back(pushed);
        contact.impulse += normal * pushed + point.frictionImpulse * side;
        weightedNormal += normal * pushed;
        load += pushed;
      }
    }
  };
}

std::optional<CollisionContact> CollisionSystem::contactOf(const CollisionPair& pair) const
{
  if (pair.trigger || !pair.colliderA || !pair.colliderB || !(m_dt > 0.0f))
  {
    return std::nullopt;
  }

  ContactSums sums;
  for (uint32_t subIndex = 0; subIndex < collisions::maxTerrainManifolds; ++subIndex)
  {
    const auto found = m_contactCache.find(ContactSolver::keyOf(pair.colliderA, pair.colliderB, subIndex));
    if (found != m_contactCache.end())
    {
      sums.add(found->second, found->second.first == pair.colliderA ? 1.0f : -1.0f);
    }
  }

  auto& contact = sums.contact;
  if (contact.points.empty())
  {
    return std::nullopt;
  }

  const float length = glm::length(sums.weightedNormal);
  contact.normal = length > 1e-6f * sums.load ? sums.weightedNormal / length : sums.firstNormal;

  // findFurthestPoint is not const only because it is virtual and caches.
  correctPoints(contact.points, contact.normal, const_cast<Collider&>(*pair.colliderA),
                const_cast<Collider&>(*pair.colliderB));
  contact.point = averagePoint(contact.points, sums.loads);

  const float toUnits = 1.0f / (PhysicsSystem::unitsPerMeter * m_dt);
  contact.relativeSpeed *= toUnits;
  contact.impulse *= toUnits;

  return contact;
}
