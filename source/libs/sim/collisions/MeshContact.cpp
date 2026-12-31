#include "MeshContact.h"
#include "FaceManifold.h"
#include "MeshBody.h"
#include "MeshFace.h"
#include "MeshManifold.h"
#include "MeshTouch.h"
#include <objects/components/collisions/Collider.h>
#include <objects/components/collisions/MeshFaces.h>
#include <objects/components/collisions/StaticMeshCollider.h>
#include <objects/components/collisions/TriangleTree.h>
#include <glm/geometric.hpp>
#include <glm/matrix.hpp>
#include <algorithm>
#include <cmath>

namespace collisions {
  namespace {
    using detail::FaceBuffers;
    using detail::MeshBody;
    using detail::MeshFrame;
    using detail::Query;
    using detail::Region;
    using detail::Scratch;

    // Faces within this of a fast body are looked at first, and their planes answer for what lies behind them.
    constexpr float nearReach = 1.0f;

    [[nodiscard]] TriangleBox localQueryBox(Collider& collider, const float reach, const glm::mat4& toLocal)
    {
      const auto& box = collider.getBoundingBox();
      const glm::vec3 low = glm::vec3(box.minX, box.minY, box.minZ) - reach;
      const glm::vec3 high = glm::vec3(box.maxX, box.maxY, box.maxZ) + reach;

      TriangleBox local;
      for (int i = 0; i < 8; ++i)
      {
        const glm::vec3 corner((i & 1) ? high.x : low.x, (i & 2) ? high.y : low.y, (i & 4) ? high.z : low.z);
        local.add(glm::vec3(toLocal * glm::vec4(corner, 1.0f)));
      }

      return local;
    }

    [[nodiscard]] Region regionOf(Collider& collider, const glm::vec3& sweep, const float pad)
    {
      const auto& box = collider.getBoundingBox();

      return { glm::dvec3(glm::vec3(box.minX, box.minY, box.minZ) - glm::abs(sweep) - pad),
               glm::dvec3(glm::vec3(box.maxX, box.maxY, box.maxZ) + glm::abs(sweep) + pad) };
    }

    // A response can turn a fast body any way, so the faces within its whole reach count. Of those past the near ones,
    // any wholly behind a plane that the near faces already hold the body with are passed over, whole branches of the
    // tree at a time.
    void collectFar(const Query& query, const MeshFrame& frame, const TriangleBox& near, const TriangleBox& far,
                    const Region& region)
    {
      Scratch& scratch = query.scratch;
      scratch.planes.clear();
      for (size_t i = 0; i < scratch.touches.size(); ++i)
      {
        keepPlane(query, i);
      }
      raiseBarriers(scratch, frame.matrix);

      const auto wanted = [&](const TriangleBox& box)
      {
        return box.overlaps(far) && !isBehind(scratch, box);
      };
      frame.mesh->faceTree().forEachWhere(wanted, [&](const uint32_t index)
      {
        TriangleBox own;
        for (const auto& corner : frame.mesh->faces().cornersOf(index))
        {
          own.add(corner);
        }
        if (own.overlaps(near))
        {
          return;
        }

        if (const auto face = faceOf(frame, index, region, scratch.face))
        {
          collectFace(query, *face);
        }
      });
    }

    // Every face's touch within reach, in this thread's scratch, which the next call reuses.
    [[nodiscard]] Scratch& touchesOf(Collider& collider, StaticMeshCollider& mesh, const glm::vec3& sweep,
                                     const glm::vec3& arrival)
    {
      static thread_local Scratch scratch;
      scratch.touches.clear();
      scratch.points.clear();
      scratch.corners.clear();
      scratch.looked = 0;
      scratch.reported = 0;

      const auto geometry = mesh.getMesh();
      auto body = MeshBody::of(collider);
      if (!geometry || !body)
      {
        return scratch;
      }

      const glm::mat4& matrix = mesh.getPlacedMatrix();
      if (detail::isFlattened(matrix))
      {
        return scratch;
      }

      const MeshFrame frame(geometry.get(), matrix);
      const float speed = glm::length(sweep);
      const Query query{ *body, sweep, arrival, speed + contactMargin, scratch };
      const Region region = regionOf(collider, sweep, query.reach + nearReach);
      const float aside = std::min(speed, nearReach) + contactMargin;
      const glm::mat4 toLocal = glm::inverse(matrix);
      const TriangleBox near = localQueryBox(collider, aside, toLocal);
      geometry->faceTree().forEachOverlapping(near, [&](const uint32_t index)
      {
        if (const auto face = faceOf(frame, index, region, scratch.face))
        {
          collectFace(query, *face);
        }
      });
      if (speed > nearReach)
      {
        collectFar(query, frame, near, localQueryBox(collider, query.reach, toLocal), region);
      }
      scratch.reported = scratch.touches.size();
      dropImplied(query);
      dropUnreachable(query);

      return scratch;
    }
  }

  std::vector<Contact> findMeshContacts(Collider& collider, StaticMeshCollider& mesh, const glm::vec3& sweep)
  {
    return contactsOf(touchesOf(collider, mesh, sweep, sweep), sweep, collider);
  }

  bool intersectsMesh(Collider& collider, StaticMeshCollider& mesh)
  {
    return isTouching(touchesOf(collider, mesh, glm::vec3(0), glm::vec3(0)));
  }

  std::optional<float> distanceToMesh(StaticMeshCollider& mesh, const glm::vec3& point, const glm::vec3& direction)
  {
    const auto geometry = mesh.getMesh();
    const glm::mat4 matrix = geometry ? mesh.getPlacedMatrix() : glm::mat4(0.0f);
    if (detail::isFlattened(matrix))
    {
      return std::nullopt;
    }

    constexpr float reach = 4.0f;
    const glm::mat4 toLocal = glm::inverse(matrix);
    TriangleBox box;
    box.add(glm::vec3(toLocal * glm::vec4(point - direction * reach, 1.0f)));
    box.add(glm::vec3(toLocal * glm::vec4(point + direction * reach, 1.0f)));

    const MeshFrame frame(geometry.get(), matrix);
    const Region around{ glm::dvec3(point - reach), glm::dvec3(point + reach) };
    FaceBuffers buffers;
    std::optional<float> nearest;
    geometry->faceTree().forEachOverlapping(box, [&](const uint32_t index)
    {
      const auto face = faceOf(frame, index, around, buffers);
      const float facing = face ? glm::dot(direction, face->normal) : 0.0f;
      if (!(facing < 0.0f))
      {
        return;
      }

      const float distance = glm::dot(face->corner(0) - point, face->normal) / facing;
      if (std::abs(distance) <= std::abs(nearest.value_or(reach)) && isOver(*face, point + direction * distance))
      {
        nearest = distance;
      }
    });

    return nearest;
  }

  MeshProbe probeMesh(Collider& collider, StaticMeshCollider& mesh, const glm::vec3& sweep, const glm::vec3& arrival)
  {
    Scratch& scratch = touchesOf(collider, mesh, sweep, arrival);
    const bool touching = isTouching(scratch);

    return { touching, contactsOf(scratch, sweep, collider), scratch.looked, scratch.reported };
  }
}
