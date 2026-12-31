#include "MeshShapeQueries.h"
#include "MeshQueries.h"
#include "PlacedMesh.h"
#include "QueryInternal.h"
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <tuple>
#include <utility>
#include <vector>

namespace {
  using namespace meshQueries;
  using namespace meshQueries::detail;

  // Hits this close together are one touch, and the one squarest on its face answers for it.
  constexpr float tiedDistance = 1e-4f;
  // A touch whose normal leans this far behind its face is from the back.
  constexpr float backLean = 1e-3f;
  // A cast this much along a face's normal, or more, comes at it from behind.
  constexpr float awayLean = 1e-6f;
  // A round shape this little inside a face is touching it, which rounding can put either side of the overlap test.
  constexpr double restingDepth = 1e-5;
  // Relative to the sizes involved, so that rounding cannot open a gap between a box and a triangle.
  constexpr double satSlack = 1e-7;

  // A triangle's corners as seen from the shape's center.
  using Triangle = std::array<glm::dvec3, 3>;

  [[nodiscard]] Triangle relativeTo(const Corners& corners, const glm::vec3& center)
  {
    const glm::dvec3 origin(center);

    return { glm::dvec3(corners[0]) - origin, glm::dvec3(corners[1]) - origin, glm::dvec3(corners[2]) - origin };
  }

  [[nodiscard]] glm::vec3 halfOf(const Shape& shape)
  {
    if (!shape.box)
    {
      return glm::abs(shape.spine) + shape.radius;
    }

    glm::vec3 half(0);
    for (int i = 0; i < 3; ++i)
    {
      half += glm::abs(shape.axes[i]) * shape.halfExtents[i];
    }

    return half;
  }

  // The point of the triangle nearest to the capsule's core, or the sphere's center, carried to at. The distance to a
  // triangle is convex along the core, so it can be narrowed down.
  [[nodiscard]] std::pair<glm::dvec3, double> nearestToCore(const Shape& shape, const Triangle& triangle,
                                                            const glm::dvec3& at)
  {
    const Corners corners{ glm::vec3(triangle[0]), glm::vec3(triangle[1]), glm::vec3(triangle[2]) };
    const glm::dvec3 spine(shape.spine);
    const auto reach = [&](const double along)
    {
      const glm::dvec3 from = at + spine * along;
      const glm::dvec3 point = closestPoint(glm::vec3(from), corners);

      return std::pair{ point, glm::distance(point, from) };
    };

    double low = -1.0;
    double high = shape.spine == glm::vec3(0) ? -1.0 : 1.0;
    for (int i = 0; i < 48 && low < high; ++i)
    {
      const double third = (high - low) / 3.0;
      if (reach(low + third).second <= reach(high - third).second)
      {
        high -= third;
      }
      else
      {
        low += third;
      }
    }

    // The ends stay exact when the nearest is one of them, as for a capsule standing on a triangle.
    const auto first = reach(low);
    const auto last = reach(high);

    return first.second <= last.second ? first : last;
  }

  // How the box, carried along dir, and the triangle come to overlap: by the separating axes, each of which allows a
  // stretch of the cast.
  struct Sweep {
    double enter = 0.0;
    double exit = 0.0;
    glm::dvec3 normal{ 0 };
    bool apart = false;

    void along(const Shape& shape, const Triangle& triangle, glm::dvec3 axis, const glm::dvec3& dir)
    {
      const double length = glm::length(axis);
      if (apart || !(length > 1e-9))
      {
        return;
      }
      axis /= length;

      double half = 0.0;
      for (int i = 0; i < 3; ++i)
      {
        half += std::abs(glm::dot(axis, glm::dvec3(shape.axes[i]))) * shape.halfExtents[i];
      }
      const glm::dvec3 on(glm::dot(axis, triangle[0]), glm::dot(axis, triangle[1]), glm::dot(axis, triangle[2]));
      const double low = std::min({ on.x, on.y, on.z });
      const double high = std::max({ on.x, on.y, on.z });
      // Each end has its own slack, so that triangles sharing an edge agree on it however far their other corners.
      const double from = low - half - satSlack * (half + std::abs(low));
      const double to = high + half + satSlack * (half + std::abs(high));
      const double speed = glm::dot(axis, dir);
      if (std::abs(speed) < 1e-9)
      {
        apart = from > 0.0 || to < 0.0;
        return;
      }

      const double first = from / speed;
      const double second = to / speed;
      // The face's own axis comes first, so another has to be clearly later to take the normal from it.
      if (std::min(first, second) > enter + (normal == glm::dvec3(0) ? 0.0 : satSlack))
      {
        enter = std::min(first, second);
        normal = speed > 0.0 ? -axis : axis;
      }
      exit = std::min(exit, std::max(first, second));
    }
  };

  [[nodiscard]] Sweep sweepBox(const Shape& shape, const Triangle& triangle, const glm::dvec3& dir, const double limit)
  {
    Sweep sweep{ 0.0, limit };
    const std::array sides{ triangle[1] - triangle[0], triangle[2] - triangle[1], triangle[0] - triangle[2] };
    sweep.along(shape, triangle, glm::cross(sides[0], sides[1]), dir);
    for (const auto& axis : shape.axes)
    {
      sweep.along(shape, triangle, glm::dvec3(axis), dir);
      for (const auto& side : sides)
      {
        sweep.along(shape, triangle, glm::cross(glm::dvec3(axis), side), dir);
      }
    }
    sweep.apart = sweep.apart || sweep.enter > sweep.exit;

    return sweep;
  }

  // The middle of the part of the triangle inside the box carried to at.
  [[nodiscard]] glm::dvec3 boxTouchPoint(const Shape& shape, const Triangle& triangle, const glm::dvec3& at)
  {
    thread_local std::vector<glm::dvec3> loop;
    thread_local std::vector<glm::dvec3> kept;
    loop.assign(triangle.begin(), triangle.end());
    for (int plane = 0; plane < 6 && !loop.empty(); ++plane)
    {
      const glm::dvec3 out = glm::dvec3(shape.axes[plane / 2]) * (plane % 2 == 0 ? 1.0 : -1.0);
      const double limit = glm::dot(out, at) + shape.halfExtents[plane / 2] * 1.001 + 1e-5;
      kept.clear();
      for (size_t i = 0; i < loop.size(); ++i)
      {
        const glm::dvec3& current = loop[i];
        const glm::dvec3& next = loop[(i + 1) % loop.size()];
        const double here = limit - glm::dot(out, current);
        const double there = limit - glm::dot(out, next);
        if (here >= 0.0)
        {
          kept.push_back(current);
        }
        if ((here >= 0.0) != (there >= 0.0))
        {
          kept.push_back(current + (next - current) * (here / (here - there)));
        }
      }
      loop.swap(kept);
    }

    glm::dvec3 sum(0);
    for (const auto& point : loop)
    {
      sum += point;
    }
    const Corners corners{ glm::vec3(triangle[0]), glm::vec3(triangle[1]), glm::vec3(triangle[2]) };

    return loop.empty() ? closestPoint(glm::vec3(at), corners) : sum / static_cast<double>(loop.size());
  }

  struct Entry {
    float distance = std::numeric_limits<float>::max();
    glm::vec3 normal{ 0 };
    bool found = false;

    void take(const float t, const glm::vec3& from)
    {
      if (!found || t < distance)
      {
        *this = { t, from, true };
      }
    }
  };

  // Where a ray from the center first comes within radius of the flat polygon's inside.
  void enterFace(const std::vector<glm::dvec3>& face, const double radius, const glm::dvec3& dir, Entry& entry)
  {
    glm::dvec3 normal = glm::cross(face[1] - face[0], face[2] - face[0]);
    const double length = glm::length(normal);
    if (!(length > 0.0))
    {
      return;
    }
    normal /= glm::dot(normal, face[0]) > 0.0 ? -length : length;
    const double speed = glm::dot(normal, dir);
    const double t = (radius + glm::dot(normal, face[0])) / speed;
    if (!(speed < 0.0 && t * -speed >= -restingDepth))
    {
      return;
    }

    const double reached = std::max(t, 0.0);
    const glm::dvec3 point = dir * reached - normal * radius;
    bool left = false;
    bool right = false;
    for (size_t i = 0; i < face.size(); ++i)
    {
      const glm::dvec3 side = face[(i + 1) % face.size()] - face[i];
      const double turn = glm::dot(glm::cross(side, point - face[i]), normal);
      left = left || turn > satSlack * glm::dot(side, side);
      right = right || turn < -satSlack * glm::dot(side, side);
    }
    if (!(left && right))
    {
      entry.take(static_cast<float>(reached), glm::vec3(normal));
    }
  }

  // The same for the polygon's rim.
  void enterRim(const std::vector<glm::dvec3>& face, const float radius, const glm::dvec3& dir, Entry& entry)
  {
    for (size_t i = 0; i < face.size(); ++i)
    {
      glm::dvec3 a = face[i];
      glm::dvec3 b = face[(i + 1) % face.size()];
      // The two triangles of an edge take it the same way round, so that their entries tie even on a graze.
      if (std::tie(b.x, b.y, b.z) < std::tie(a.x, a.y, a.z))
      {
        std::swap(a, b);
      }
      // The float ray starts beside the edge: from far off, its rounding would be larger than the shape.
      const double near = std::max(glm::dot((a + b) * 0.5, dir) - glm::distance(a, b) - radius, 0.0);
      const glm::dvec3 origin = dir * near;
      const CapsuleSegment edge{ glm::vec3(a - origin), glm::vec3(b - origin) };
      float t = 0.0f;
      glm::vec3 normal(0);
      if (queryDetail::rayCapsule(glm::vec3(0), glm::vec3(dir), edge, radius, std::numeric_limits<float>::max(), t,
                                  normal))
      {
        entry.take(static_cast<float>(near) + t, normal);
      }
    }
  }

  // A sphere meets the triangle rounded by its radius; a capsule meets the prism the triangle sweeps along its core,
  // rounded alike.
  [[nodiscard]] Entry enterRound(const Shape& shape, const Triangle& triangle, const glm::dvec3& dir)
  {
    thread_local std::vector<glm::dvec3> face;
    Entry entry;
    const auto meet = [&]
    {
      enterFace(face, shape.radius, dir, entry);
      enterRim(face, shape.radius, dir, entry);
    };

    const glm::dvec3 spine(shape.spine);
    if (shape.spine == glm::vec3(0))
    {
      face.assign(triangle.begin(), triangle.end());
      meet();
      return entry;
    }

    for (const glm::dvec3& offset : { spine, -spine })
    {
      face = { triangle[0] + offset, triangle[1] + offset, triangle[2] + offset };
      meet();
    }
    for (int i = 0; i < 3; ++i)
    {
      const glm::dvec3& a = triangle[i];
      const glm::dvec3& b = triangle[(i + 1) % 3];
      face = { a - spine, b - spine, b + spine, a + spine };
      meet();
    }

    return entry;
  }

  // What one triangle makes of the cast on its own.
  struct Touch {
    float distance = 0.0f;
    glm::vec3 normal{ 0 };
    // How squarely the contact normal stands on the triangle's front.
    float square = 0.0f;
    uint32_t triangle = std::numeric_limits<uint32_t>::max();
    // The cast does not leave through the front, as a ray that meets the triangle does not.
    bool approached = false;

    [[nodiscard]] bool inFront() const { return square >= -backLean; }
  };

  // Whether the other triangle lies on or behind the face's plane, as the two sides of an outward edge or corner do.
  [[nodiscard]] bool isFoldedBehind(const Placed& placed, const uint32_t face, const uint32_t other)
  {
    const Corners corners = placed.corners(face);
    const glm::dvec3 normal(faceNormal(corners, !placed.inverse).value_or(glm::vec3(0)));

    return std::ranges::all_of(placed.corners(other), [&](const glm::vec3& corner)
    {
      const glm::dvec3 from = glm::dvec3(corner) - glm::dvec3(corners[0]);

      return glm::dot(from, normal) <= restingDepth + satSlack * 10.0 * glm::length(from);
    });
  }

  // Whether one touch, approached, and another, on its front, are the two faces of an outward edge met at once.
  [[nodiscard]] bool completes(const Placed& placed, const Touch& face, const Touch& front)
  {
    return face.approached && front.inFront() && std::abs(face.distance - front.distance) <= tiedDistance &&
           isFoldedBehind(placed, face.triangle, front.triangle);
  }

  // Touches that are only one of the two, by distance, until another completes them.
  struct Waiting {
    std::multimap<float, Touch> faces;
    std::multimap<float, Touch> fronts;

    void clear()
    {
      faces.clear();
      fronts.clear();
    }

    void dropBeyond(const float distance)
    {
      faces.erase(faces.upper_bound(distance), faces.end());
      fronts.erase(fronts.upper_bound(distance), fronts.end());
    }
  };

  // A surface is met where a triangle touched is approached and one, maybe another, is touched on its front. At an
  // outward edge sharper than a right angle no single triangle is both.
  struct Nearest {
    float limit;
    Touch best;
    Waiting& waiting;

    [[nodiscard]] bool found() const { return best.triangle != std::numeric_limits<uint32_t>::max(); }

    // Nothing farther can change the hit: a touch tied with the best may need a partner tied with itself.
    [[nodiscard]] float horizon() const
    {
      return found() ? std::min(best.distance + 2.0f * tiedDistance, limit) : limit;
    }

    // Nearer wins; among one touch, the squarer face, then the lower triangle.
    void take(const Touch& touch)
    {
      const bool tied = found() && std::abs(touch.distance - best.distance) <= tiedDistance;
      const bool squarer = touch.square > best.square ||
                           (touch.square == best.square && touch.triangle < best.triangle);
      if (!found() || (tied ? squarer : touch.distance < best.distance))
      {
        best = touch;
      }
    }

    // Only touches of the other kind about as far can complete this one, so that no others are compared.
    void pair(const Placed& placed, const Touch& touch)
    {
      const auto& others = touch.approached ? waiting.fronts : waiting.faces;
      const float to = touch.distance + 2.0f * tiedDistance;
      for (auto other = others.lower_bound(touch.distance - 2.0f * tiedDistance);
           other != others.end() && other->first <= to; ++other)
      {
        if (touch.approached ? completes(placed, touch, other->second) : completes(placed, other->second, touch))
        {
          take(other->second);
          take(touch);
        }
      }
      (touch.approached ? waiting.faces : waiting.fronts).emplace(touch.distance, touch);
    }

    void offer(const Placed& placed, const Touch& touch)
    {
      if (touch.distance > horizon() || (!touch.approached && !touch.inFront()))
      {
        return;
      }
      if (touch.approached && touch.inFront())
      {
        take(touch);
      }
      else
      {
        pair(placed, touch);
      }
      waiting.dropBeyond(horizon());
    }
  };

  void castAtTriangle(const Placed& placed, const Shape& shape, const uint32_t index, const glm::vec3& dir,
                      Nearest& nearest)
  {
    const Corners corners = placed.corners(index);
    const auto front = faceNormal(corners, !placed.inverse);
    if (!front)
    {
      return;
    }

    const Triangle triangle = relativeTo(corners, shape.center);
    Entry entry;
    if (shape.box)
    {
      const Sweep sweep = sweepBox(shape, triangle, glm::dvec3(dir), nearest.limit + tiedDistance);
      if (!sweep.apart && sweep.normal != glm::dvec3(0))
      {
        entry.take(static_cast<float>(sweep.enter), glm::vec3(sweep.normal));
      }
    }
    else
    {
      entry = enterRound(shape, triangle, glm::dvec3(dir));
    }

    if (entry.found)
    {
      nearest.offer(placed, { entry.distance, entry.normal, glm::dot(entry.normal, *front), index,
                              glm::dot(dir, *front) <= awayLean });
    }
  }

  // The box, in the mesh's space, that holds what a world box of these half extents becomes there.
  [[nodiscard]] glm::vec3 localHalf(const Placed& placed, const glm::vec3& half, const glm::vec3& center)
  {
    return magnitudes(*placed.inverse) * (half + tiedDistance) + placed.pad(center);
  }

  [[nodiscard]] glm::vec3 touchPoint(const Placed& placed, const Shape& shape, const Nearest& nearest,
                                     const glm::vec3& dir)
  {
    const Triangle triangle = relativeTo(placed.corners(nearest.best.triangle), shape.center);
    const glm::dvec3 at = glm::dvec3(dir) * static_cast<double>(nearest.best.distance);
    const glm::dvec3 point = shape.box ? boxTouchPoint(shape, triangle, at)
                                       : nearestToCore(shape, triangle, at).first;

    return glm::vec3(glm::dvec3(shape.center) + point);
  }
}

namespace meshQueries {
  bool shapeOverlapsMesh(StaticMeshCollider& collider, const Shape& shape)
  {
    const auto placed = place(collider);
    if (!placed)
    {
      return false;
    }

    const auto touches = [&](const uint32_t index)
    {
      const Triangle triangle = relativeTo(placed->corners(index), shape.center);
      if (shape.box)
      {
        return !sweepBox(shape, triangle, glm::dvec3(0), 0.0).apart;
      }

      // Most candidates are settled by the center alone, without the search along the core.
      const Corners corners{ glm::vec3(triangle[0]), glm::vec3(triangle[1]), glm::vec3(triangle[2]) };
      const double fromCenter = glm::length(closestPoint(glm::vec3(0), corners));
      const double radius = shape.radius;

      return fromCenter <= radius || (fromCenter <= radius + glm::length(shape.spine) &&
                                      nearestToCore(shape, triangle, glm::dvec3(0)).second <= radius);
    };

    if (!placed->inverse)
    {
      return anyTriangle(*placed, touches);
    }

    const glm::vec3 local = placed->toLocal(shape.center);
    const glm::vec3 half = localHalf(*placed, halfOf(shape), shape.center);

    return placed->mesh.tree().anyOverlapping({ local - half, local + half }, touches);
  }

  std::optional<MeshHit> castMesh(StaticMeshCollider& collider, const Shape& shape, const glm::vec3& dir,
                                  const float maxDistance)
  {
    const auto placed = place(collider);
    if (!placed)
    {
      return std::nullopt;
    }

    thread_local Waiting waiting;
    waiting.clear();
    Nearest nearest{ maxDistance, {}, waiting };
    const auto meet = [&](const uint32_t index)
    {
      castAtTriangle(*placed, shape, index, dir, nearest);

      return nearest.horizon();
    };

    if (placed->inverse)
    {
      placed->mesh.tree().forEachAlongRay(placed->toLocal(shape.center), *placed->inverse * dir, maxDistance,
                                          localHalf(*placed, halfOf(shape), shape.center), meet);
    }
    else
    {
      anyTriangle(*placed, [&](const uint32_t index)
      {
        meet(index);
        return false;
      });
    }

    if (!nearest.found())
    {
      return std::nullopt;
    }

    return MeshHit{ touchPoint(*placed, shape, nearest, dir), nearest.best.normal, nearest.best.distance };
  }
}
