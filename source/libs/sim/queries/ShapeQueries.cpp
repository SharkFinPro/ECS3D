#include "SceneQueries.h"
#include "QueryCache.h"
#include "QueryInternal.h"
#include "ShapeCast.h"
#include <Log.h>
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <objects/components/Transform.h>
#include <objects/components/collisions/Collider.h>
#include <glm/geometric.hpp>
#include <algorithm>
#include <cmath>
#include <exception>
#include <limits>
#include <memory>
#include <string>
#include <tuple>

using namespace queryDetail;

namespace {
  // These run from scripts on the tick loop, which no native exception may unwind through.
  template <typename Query>
  void guarded(const char* name, const Query& query)
  {
    try
    {
      query();
    }
    catch (const std::exception& error)
    {
      Log::error(LogCategory::engine, std::string(name) + " failed: " + error.what());
    }
  }

  // Zero when the direction, origin or distance cannot be queried with.
  [[nodiscard]] glm::vec3 unitDirection(const glm::vec3& origin, const glm::vec3& direction, const float maxDistance)
  {
    const float length = glm::length(direction);
    const bool sound = isFinite(origin) && isFinite(direction) && std::isfinite(length) && length > 1e-8f &&
                       maxDistance >= 0.0f;

    return sound ? direction / length : glm::vec3(0);
  }

  // An unlimited distance becomes the longest finite one, since a terrain ray refuses an infinite length.
  [[nodiscard]] float finiteReach(const float maxDistance)
  {
    return std::min(maxDistance, std::numeric_limits<float>::max());
  }

  [[nodiscard]] bool hasSize(const float size)
  {
    return size > 0.0f && std::isfinite(2.0f * size);
  }

  [[nodiscard]] bool haveSize(const glm::vec3& halfExtents)
  {
    return hasSize(halfExtents.x) && hasSize(halfExtents.y) && hasSize(halfExtents.z);
  }

  [[nodiscard]] bool isSound(const QueryShape& shape)
  {
    if (!isFinite(shape.center))
    {
      return false;
    }

    switch (shape.kind)
    {
      case QueryShape::Kind::sphere:
        return hasSize(shape.radius);
      case QueryShape::Kind::box:
        return isFinite(shape.rotation) && haveSize(shape.halfExtents);
      case QueryShape::Kind::capsule:
        return isFinite(shape.rotation) && hasSize(shape.radius) && shape.halfHeight >= 0.0f &&
               std::isfinite(2.0f * shape.halfHeight);
    }

    return false;
  }

  struct Target {
    std::shared_ptr<Collider> collider;
    const Transform* transform = nullptr;
  };

  // Empty when the filter leaves the object out, or it has nowhere to be.
  [[nodiscard]] Target targetOf(const std::shared_ptr<Object>& object, const QueryFilter& filter,
                                const IgnoredBody& ignored)
  {
    if (ignored.skips(object))
    {
      return {};
    }

    auto collider = queryCollider(object, filter.layerMask, filter.includeTriggers);
    const auto* transform = object->findComponent<Transform>(ComponentType::transform);

    return collider && transform ? Target{ std::move(collider), transform } : Target{};
  }

  struct Nearest {
    QueryHit& hit;
    float distance;
    uint64_t order = 0;
    bool found = false;
  };

  struct Cast {
    ShapeProbe& probe;
    glm::vec3 dir;
    float maxDistance;
  };

  // Every candidate is measured over the whole cast, so the order they are tried in changes nothing. A tie goes to
  // the later object, as in raycast.
  void castAt(const std::shared_ptr<Object>& object, const uint64_t order, const Cast& cast, const QueryFilter& filter,
              const IgnoredBody& ignored, Nearest& nearest)
  {
    const auto [collider, transform] = targetOf(object, filter, ignored);
    if (!collider)
    {
      return;
    }

    const auto contact = castShape(cast.probe, collider, *transform, cast.dir, cast.maxDistance);
    if (contact && (!nearest.found || contact->distance < nearest.distance ||
                    (contact->distance == nearest.distance && order > nearest.order)))
    {
      nearest.found = true;
      nearest.order = order;
      nearest.distance = contact->distance;
      nearest.hit = { object->getUUID(), contact->point, contact->normal, contact->distance };
    }
  }

  struct Met {
    float distance;
    uint64_t order;
    QueryHit hit;
  };

  struct Ray {
    glm::vec3 origin;
    glm::vec3 dir;
    float maxDistance;
  };

  void meet(const std::shared_ptr<Object>& object, const uint64_t order, const Ray& ray, const QueryFilter& filter,
            const IgnoredBody& ignored, std::vector<Met>& met)
  {
    const auto [collider, transform] = targetOf(object, filter, ignored);
    float t = 0.0f;
    glm::vec3 normal(0);
    if (collider && rayCollider(collider, *transform, ray.origin, ray.dir, ray.maxDistance, t, normal))
    {
      met.push_back({ t, order, { object->getUUID(), ray.origin + ray.dir * t, normal, t } });
    }
  }

  void appendNearestFirst(std::vector<Met>& met, std::vector<QueryHit>& results)
  {
    std::ranges::sort(met, [](const Met& a, const Met& b)
    {
      return std::tie(a.distance, a.order) < std::tie(b.distance, b.order);
    });

    for (const auto& entry : met)
    {
      results.push_back(entry.hit);
    }
  }

  void overlapAt(const std::shared_ptr<Object>& object, ShapeProbe& probe, const QueryFilter& filter,
                 const IgnoredBody& ignored, std::vector<uuids::uuid>& results)
  {
    const auto [collider, transform] = targetOf(object, filter, ignored);
    if (collider && shapeOverlaps(probe, collider, *transform))
    {
      results.push_back(object->getUUID());
    }
  }
}

bool SceneQueries::shapeCast(ObjectManager& objectManager, const QueryShape& shape, const glm::vec3& direction,
                             const float maxDistance, const QueryFilter& filter, QueryHit& hit)
{
  bool found = false;
  guarded("shapeCast", [&]
  {
    const glm::vec3 dir = unitDirection(shape.center, direction, maxDistance);
    if (dir == glm::vec3(0) || !isSound(shape))
    {
      return;
    }

    const Cast cast{ ShapeProbe::of(shape), dir, finiteReach(maxDistance) };
    const IgnoredBody ignored(objectManager, filter.ignoreObject);
    Nearest nearest{ hit, cast.maxDistance };
    QueryCache& cache = QueryCache::of(objectManager);
    for (const auto& [object, order, entry] :
         cache.alongBox(shape.center, cast.probe.halfExtents(), dir, cast.maxDistance))
    {
      if (entry <= nearest.distance)
      {
        castAt(object->shared_from_this(), order, cast, filter, ignored, nearest);
      }
    }
    found = nearest.found;
  });

  return found;
}

bool SceneQueries::shapeCastBruteForce(ObjectManager& objectManager, const QueryShape& shape,
                                       const glm::vec3& direction, const float maxDistance, const QueryFilter& filter,
                                       QueryHit& hit)
{
  const glm::vec3 dir = unitDirection(shape.center, direction, maxDistance);
  if (dir == glm::vec3(0) || !isSound(shape))
  {
    return false;
  }

  const Cast cast{ ShapeProbe::of(shape), dir, finiteReach(maxDistance) };
  const IgnoredBody ignored(objectManager, filter.ignoreObject);
  Nearest nearest{ hit, cast.maxDistance };
  const auto& objects = objectManager.getAllObjects();
  for (size_t index = 0; index < objects.size(); ++index)
  {
    castAt(objects[index], index, cast, filter, ignored, nearest);
  }

  return nearest.found;
}

void SceneQueries::raycastAll(ObjectManager& objectManager, const glm::vec3& origin, const glm::vec3& direction,
                              const float maxDistance, const QueryFilter& filter, std::vector<QueryHit>& results)
{
  guarded("raycastAll", [&]
  {
    const glm::vec3 dir = unitDirection(origin, direction, maxDistance);
    if (dir == glm::vec3(0))
    {
      return;
    }

    const IgnoredBody ignored(objectManager, filter.ignoreObject);
    const Ray ray{ origin, dir, finiteReach(maxDistance) };
    std::vector<Met> met;
    QueryCache& cache = QueryCache::of(objectManager);
    for (const auto& [object, order, entry] : cache.alongRay(origin, dir, ray.maxDistance))
    {
      meet(object->shared_from_this(), order, ray, filter, ignored, met);
    }
    appendNearestFirst(met, results);
  });
}

void SceneQueries::raycastAllBruteForce(ObjectManager& objectManager, const glm::vec3& origin,
                                        const glm::vec3& direction, const float maxDistance, const QueryFilter& filter,
                                        std::vector<QueryHit>& results)
{
  const glm::vec3 dir = unitDirection(origin, direction, maxDistance);
  if (dir == glm::vec3(0))
  {
    return;
  }

  const IgnoredBody ignored(objectManager, filter.ignoreObject);
  std::vector<Met> met;
  const auto& objects = objectManager.getAllObjects();
  for (size_t index = 0; index < objects.size(); ++index)
  {
    meet(objects[index], index, { origin, dir, finiteReach(maxDistance) }, filter, ignored, met);
  }
  appendNearestFirst(met, results);
}

void SceneQueries::overlapShape(ObjectManager& objectManager, const QueryShape& shape, const QueryFilter& filter,
                                std::vector<uuids::uuid>& results)
{
  guarded("overlapShape", [&]
  {
    if (!isSound(shape))
    {
      return;
    }

    if (shape.kind == QueryShape::Kind::sphere)
    {
      overlapSphere(objectManager, shape.center, shape.radius, filter.layerMask, filter.ignoreObject, results,
                    filter.includeTriggers);
      return;
    }

    ShapeProbe& probe = ShapeProbe::of(shape);
    const IgnoredBody ignored(objectManager, filter.ignoreObject);
    QueryCache& cache = QueryCache::of(objectManager);
    for (const auto& candidate : cache.nearSphere(shape.center, glm::length(probe.halfExtents())))
    {
      overlapAt(candidate.object->shared_from_this(), probe, filter, ignored, results);
    }
  });
}

void SceneQueries::overlapShapeBruteForce(ObjectManager& objectManager, const QueryShape& shape,
                                          const QueryFilter& filter, std::vector<uuids::uuid>& results)
{
  if (!isSound(shape))
  {
    return;
  }

  ShapeProbe& probe = ShapeProbe::of(shape);
  const IgnoredBody ignored(objectManager, filter.ignoreObject);
  for (const auto& object : objectManager.getAllObjects())
  {
    overlapAt(object, probe, filter, ignored, results);
  }
}
