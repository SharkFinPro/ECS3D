#include "WorldBindings.h"
#include "BindingContext.h"
#include <Log.h>
#include <SceneQueryTypes.h>
#include <glm/vec3.hpp>
#include <uuid.h>
#include <cstring>
#include <exception>
#include <string>
#include <vector>

namespace {
  thread_local std::vector<ScriptQueryHit> s_hits;
  thread_local std::string s_uuids;

  [[nodiscard]] glm::vec3 toVector(const float (&values)[3])
  {
    return { values[0], values[1], values[2] };
  }

  [[nodiscard]] QueryShape shapeOf(const ScriptQuery& query)
  {
    return { .kind = static_cast<QueryShape::Kind>(query.shape), .center = toVector(query.origin),
             .rotation = toVector(query.rotation), .halfExtents = toVector(query.halfExtents),
             .radius = query.radius, .halfHeight = 0.5f * query.height };
  }

  // An empty or malformed ignore uuid ignores nothing.
  [[nodiscard]] QueryFilter filterOf(const ScriptQuery& query)
  {
    const std::string ignore = query.ignoreUuid ? query.ignoreUuid : "";

    return { .layerMask = query.layerMask, .ignoreObject = uuids::uuid::from_string(ignore).value_or(uuids::uuid{}),
             .includeTriggers = query.includeTriggers != 0 };
  }

  [[nodiscard]] ScriptQueryHit toScript(const QueryHit& hit)
  {
    ScriptQueryHit out{ .distance = hit.distance,
                        .point = { hit.point.x, hit.point.y, hit.point.z },
                        .normal = { hit.normal.x, hit.normal.y, hit.normal.z },
                        .uuid = {} };
    std::memcpy(out.uuid, uuids::to_string(hit.object).data(), sizeof(out.uuid));

    return out;
  }

  // An exception must not reach the managed caller.
  template<typename Query>
  void guarded(const Query& query)
  {
    try
    {
      query();
    }
    catch (const std::exception& error)
    {
      Log::error(LogCategory::script, std::string("Scene query failed: ") + error.what());
    }
  }
}

int32_t WorldBindingsProvider::bindRaycastAll(const ScriptQuery* query, const ScriptQueryHit** hits)
{
  s_hits.clear();
  guarded([query]
  {
    const auto objectManager = BindingContext::getObjectManager();
    const auto raycastAll = BindingContext::getShapeQueries().raycastAll;
    if (!objectManager || !raycastAll)
    {
      return;
    }

    std::vector<QueryHit> found;
    raycastAll(*objectManager, toVector(query->origin), toVector(query->direction), query->maxDistance,
               filterOf(*query), found);
    for (const auto& hit : found)
    {
      s_hits.push_back(toScript(hit));
    }
  });
  *hits = s_hits.data();

  return static_cast<int32_t>(s_hits.size());
}

bool WorldBindingsProvider::bindShapeCast(const ScriptQuery* query, ScriptQueryHit* hit)
{
  bool found = false;
  guarded([query, hit, &found]
  {
    const auto objectManager = BindingContext::getObjectManager();
    const auto shapeCast = BindingContext::getShapeQueries().shapeCast;
    QueryHit result;
    if (objectManager && shapeCast &&
        shapeCast(*objectManager, shapeOf(*query), toVector(query->direction), query->maxDistance, filterOf(*query),
                  result))
    {
      *hit = toScript(result);
      found = true;
    }
  });

  return found;
}

int32_t WorldBindingsProvider::bindOverlapShape(const ScriptQuery* query, const char** uuids)
{
  int32_t count = 0;
  s_uuids.clear();
  guarded([query, &count]
  {
    const auto objectManager = BindingContext::getObjectManager();
    const auto overlapShape = BindingContext::getShapeQueries().overlapShape;
    if (!objectManager || !overlapShape)
    {
      return;
    }

    std::vector<uuids::uuid> found;
    overlapShape(*objectManager, shapeOf(*query), filterOf(*query), found);
    for (const auto& uuid : found)
    {
      s_uuids += uuids::to_string(uuid);
    }
    count = static_cast<int32_t>(found.size());
  });
  *uuids = s_uuids.data();

  return count;
}
