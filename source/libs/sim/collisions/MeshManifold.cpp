#include "MeshManifold.h"
#include "FaceManifold.h"
#include "MeshBody.h"
#include "MeshContact.h"
#include <objects/components/collisions/Collider.h>
#include <glm/geometric.hpp>
#include <glm/matrix.hpp>
#include <glm/vector_relational.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <ranges>
#include <span>
#include <tuple>
#include <utility>

namespace collisions::detail {
  namespace {
    constexpr float minimumContactDepth = 1e-6f;
    // The most planes that are kept to answer for what lies behind them. More change little and cost on every face.
    constexpr size_t maxPlanes = 256;
    // The most planes, each of its own direction, that far parts of the mesh are held to. Each costs on every branch of
    // the tree, and on curved ground that opens toward the body none of them helps.
    constexpr size_t maxBarriers = 24;
    // Planes no further apart than rounding, in direction and depth, answer alike.
    constexpr float samePlane = 1e-5f;

    [[nodiscard]] std::span<const glm::vec3> cornersOf(const Scratch& scratch, const Touch& touch)
    {
      return { scratch.corners.data() + touch.cornerFirst, touch.cornerCount };
    }

    // Whether a plane already keeps all of the touch's face off the body. One that pushes the same way no deeper is
    // not: it merges, and brings its points.
    [[nodiscard]] bool isImplied(const Query& query, const size_t index)
    {
      const Touch& touch = query.scratch.touches[index];
      const auto implies = [&](const Plane& plane)
      {
        const bool merges = glm::dot(plane.normal, touch.normal) >= sameDirectionCosine &&
                            touch.depth <= plane.depth + detail::dedupeDistance;

        return plane.touch != index && !merges &&
               furthestAlong(cornersOf(query.scratch, touch), plane.normal) - plane.offset <=
                 plane.depth + detail::dedupeDistance;
      };

      return std::ranges::any_of(query.scratch.planes, implies);
    }

    // How far the touch's direction has to push to keep the body out over the tick.
    [[nodiscard]] float needOf(const float depth, const glm::vec3& normal, const glm::vec3& sweep)
    {
      return depth + std::max(glm::dot(sweep, -normal), 0.0f);
    }

    // Body surface points pressing along one direction, with how far each is past the mesh now.
    struct Group {
      glm::vec3 normal;
      float deepest;
      std::vector<Candidate> points;
    };

    // Clipping a two-point feature goes out and back, and neighbors meet on a seam, so a point can arrive twice.
    void add(std::vector<Candidate>& points, const Candidate& candidate)
    {
      const auto known = std::ranges::find_if(points, [&candidate](const Candidate& kept)
      {
        return glm::distance(kept.point, candidate.point) < detail::dedupeDistance;
      });
      if (known == points.end())
      {
        points.push_back(candidate);
      }
      else
      {
        known->depth = std::max(known->depth, candidate.depth);
      }
    }

    // The points with each place once, or no more than limit of them. A group can hold thousands, so no more than that
    // are compared with each.
    [[nodiscard]] std::vector<Candidate> distinctOf(const std::vector<Candidate>& points, const size_t limit)
    {
      std::vector<Candidate> distinct;
      for (size_t i = 0; i < points.size() && distinct.size() <= limit; ++i)
      {
        add(distinct, points[i]);
      }

      return distinct;
    }

    // A line lying along the mesh is cut at each triangle it crosses; only its ends help hold it. A line standing
    // further off at one end keeps its cuts, which are where a fast body is caught first.
    [[nodiscard]] std::optional<std::array<Candidate, 2>> endsOfLine(const std::vector<Candidate>& points)
    {
      if (points.size() < 3)
      {
        return std::nullopt;
      }
      const auto furthestFrom = [&points](const glm::vec3& from)
      {
        return *std::ranges::max_element(points, {}, [&from](const Candidate& c)
        {
          return glm::distance(c.point, from);
        });
      };
      const Candidate first = furthestFrom(points.front().point);
      const Candidate second = furthestFrom(first.point);
      // One place listed over and over is not a line.
      if (!(glm::distance(first.point, second.point) > detail::dedupeDistance))
      {
        return std::nullopt;
      }
      const glm::vec3 along = glm::normalize(second.point - first.point);
      const float depths = (second.depth - first.depth) / glm::distance(first.point, second.point);
      const bool straight = std::abs(second.depth - first.depth) < contactMargin
        && std::ranges::all_of(points, [&](const Candidate& c)
      {
        const float at = glm::dot(c.point - first.point, along);

        return glm::distance(c.point, first.point + along * at) < detail::dedupeDistance &&
               c.depth < first.depth + depths * at + detail::dedupeDistance;
      });

      return straight ? std::optional(std::array{ first, second }) : std::nullopt;
    }

    // The middle of the box around the points, which how often a place is listed does not move.
    [[nodiscard]] glm::vec3 middleOf(const std::vector<Candidate>& points)
    {
      glm::vec3 low = points.front().point;
      glm::vec3 high = low;
      for (const auto& candidate : points)
      {
        low = glm::min(low, candidate.point);
        high = glm::max(high, candidate.point);
      }

      return (low + high) * 0.5f;
    }

    // At most four of the points: the far ends of the patch and the widest on each side between them, which span a
    // face's corners, with the deepest in place of the one nearest it.
    [[nodiscard]] std::vector<Candidate> picksOf(const Group& group)
    {
      const auto& points = group.points;
      if (const auto ends = endsOfLine(points))
      {
        return { ends->begin(), ends->end() };
      }
      if (const auto few = distinctOf(points, 4); few.size() <= 4)
      {
        return few;
      }

      const auto furthest = [&points](const auto& measure)
      {
        return *std::ranges::max_element(points, {}, measure);
      };

      const glm::vec3 middle = middleOf(points);
      const Candidate first = furthest([&](const Candidate& c) { return glm::distance(c.point, middle); });
      const Candidate second = furthest([&](const Candidate& c) { return glm::distance(c.point, first.point); });
      const glm::vec3 side = glm::cross(group.normal, second.point - first.point);
      std::vector<Candidate> chosen{ first, second,
                                     furthest([&](const Candidate& c) { return glm::dot(side, c.point); }),
                                     furthest([&](const Candidate& c) { return -glm::dot(side, c.point); }) };

      const Candidate deepest = furthest([](const Candidate& c) { return c.depth; });
      const auto nearest = std::ranges::min_element(chosen, {}, [&deepest](const Candidate& c)
      {
        return glm::distance(c.point, deepest.point);
      });
      if (deepest.depth > nearest->depth + detail::dedupeDistance)
      {
        *nearest = deepest;
      }

      return distinctOf(chosen, chosen.size());
    }

    // The picks, each as deep as any point listed at its place.
    [[nodiscard]] std::vector<Candidate> corners(const Group& group)
    {
      auto picks = picksOf(group);
      for (auto& pick : picks)
      {
        for (const auto& candidate : group.points)
        {
          if (glm::distance(candidate.point, pick.point) < detail::dedupeDistance)
          {
            pick.depth = std::max(pick.depth, candidate.depth);
          }
        }
      }

      return picks;
    }

    [[nodiscard]] Contact makeContact(const Group& group, const glm::vec3& sweep)
    {
      const std::vector<Candidate> points = corners(group);

      float advance = std::max(glm::dot(sweep, -group.normal), 0.0f);
      if (!(group.deepest + advance > minimumContactDepth))
      {
        advance = minimumContactDepth - group.deepest;
      }

      Contact contact{ group.normal * (group.deepest + advance), points.front().point };
      contact.advance = advance;
      if (points.size() < 2)
      {
        return contact;
      }

      contact.pointCount = static_cast<std::uint8_t>(points.size());
      for (size_t i = 0; i < points.size(); ++i)
      {
        contact.points[i] = points[i].point;
        contact.depths[i] = points[i].depth;
      }

      return contact;
    }

    // Deepest first picks which are kept, but depths trade places from tick to tick, and the solver warm starts a
    // contact by its place. Directions this far apart keep theirs.
    void sortByDirection(std::vector<Group>& groups)
    {
      std::ranges::sort(groups, {}, [](const Group& group)
      {
        return glm::dot(group.normal, glm::vec3(0.771f, 0.514f, 0.376f));
      });
    }

    // The touches the sweep goes furthest into first, and by direction and place among equals, so the order does not
    // follow the tree's.
    void sortByNeed(Scratch& scratch, const glm::vec3& sweep)
    {
      std::ranges::sort(scratch.touches, [&](const Touch& a, const Touch& b)
      {
        const auto key = [&](const Touch& touch)
        {
          const glm::vec3 point = touch.count > 0 ? scratch.points[touch.first].point : glm::vec3(0);

          return std::make_tuple(-needOf(touch.depth, touch.normal, sweep), touch.normal.x, touch.normal.y,
                                 touch.normal.z, point.x, point.y, point.z);
        };

        return key(a) < key(b);
      });
    }

    // One group for each direction, at most maxMeshManifolds, each as deep as its deepest touch. A sphere has one
    // surface point along a direction, so a group of it keeps the first alone.
    [[nodiscard]] std::vector<Group> groupsOf(Scratch& scratch, const glm::vec3& sweep, const bool onePoint)
    {
      sortByNeed(scratch, sweep);

      std::vector<Group> groups;
      for (const auto& touch : scratch.touches)
      {
        auto same = std::ranges::find_if(groups, [&touch](const Group& group)
        {
          return glm::dot(touch.normal, group.normal) >= sameDirectionCosine;
        });
        if (same == groups.end())
        {
          if (groups.size() == maxMeshManifolds)
          {
            continue;
          }
          groups.push_back({ touch.normal, touch.depth, {} });
          same = groups.end() - 1;
        }
        else if (onePoint)
        {
          continue;
        }

        same->deepest = std::max(same->deepest, touch.depth);
        const auto first = scratch.points.begin() + static_cast<std::ptrdiff_t>(touch.first);
        same->points.insert(same->points.end(), first, first + static_cast<std::ptrdiff_t>(touch.count));
      }
      sortByDirection(groups);

      return groups;
    }
  }

  void keepPlane(const Query& query, const size_t index)
  {
    const Touch& touch = query.scratch.touches[index];
    auto& planes = query.scratch.planes;
    const bool known = std::ranges::any_of(planes, [&touch](const Plane& plane)
    {
      return glm::distance(touch.normal, plane.normal) <= samePlane &&
             std::abs(touch.depth - plane.depth) <= samePlane;
    });
    if (!known && planes.size() < maxPlanes)
    {
      planes.push_back({ touch.normal, touch.depth,
                         glm::dot(query.body.surfacePoint(-touch.normal), touch.normal), index });
    }
  }

  namespace {
    // Starts the planes with those of the touches that wanted picks.
    template<typename Wanted>
    void restartPlanes(const Query& query, const Wanted& wanted)
    {
      query.scratch.planes.clear();
      for (size_t i = 0; i < query.scratch.touches.size(); ++i)
      {
        if (wanted(query.scratch.touches[i]))
        {
          keepPlane(query, i);
        }
      }
    }
  }

  void dropImplied(const Query& query)
  {
    auto& touches = query.scratch.touches;
    std::ranges::sort(touches, [](const Touch& a, const Touch& b)
    {
      return std::make_tuple(a.depth, a.normal.x, a.normal.y, a.normal.z) <
             std::make_tuple(b.depth, b.normal.x, b.normal.y, b.normal.z);
    });

    restartPlanes(query, [](const Touch& touch) { return touch.lifts; });
    for (size_t i = 0; i < touches.size(); ++i)
    {
      touches[i].dropped = isImplied(query, i);
      if (!touches[i].dropped)
      {
        keepPlane(query, i);
      }
    }

    restartPlanes(query, [](const Touch& touch) { return !touch.dropped && !touch.leans; });
    for (size_t i = touches.size(); i-- > 0;)
    {
      if (touches[i].dropped || !touches[i].leans)
      {
        continue;
      }

      touches[i].dropped = isImplied(query, i);
      if (!touches[i].dropped)
      {
        keepPlane(query, i);
      }
    }
    std::erase_if(touches, [](const Touch& touch) { return touch.dropped; });
  }

  void dropUnreachable(const Query& query)
  {
    auto& touches = query.scratch.touches;
    float nearest = std::numeric_limits<float>::lowest();
    for (const auto& touch : touches)
    {
      nearest = std::max(nearest, touch.depth);
    }

    const float longest = glm::length(query.sweep) + leanTolerance;
    std::erase_if(touches, [&](const Touch& touch)
    {
      const bool resting = touch.depth >= nearest &&
                           needOf(touch.depth, touch.normal, query.sweep) > -contactMargin;

      return !(-touch.depth <= longest) && !resting;
    });
  }

  void raiseBarriers(Scratch& scratch, const glm::mat4& matrix)
  {
    std::ranges::sort(scratch.planes, std::ranges::greater{}, &Plane::depth);

    scratch.barriers.clear();
    std::vector<glm::vec3>& directions = scratch.polygon;
    directions.clear();
    for (const Plane& plane : scratch.planes)
    {
      const bool known = std::ranges::any_of(directions, [&plane](const glm::vec3& direction)
      {
        return glm::dot(direction, plane.normal) >= sameDirectionCosine;
      });
      if (known || directions.size() == maxBarriers)
      {
        continue;
      }

      directions.push_back(plane.normal);
      const float limit = plane.depth + detail::dedupeDistance + plane.offset -
                          glm::dot(glm::vec3(matrix[3]), plane.normal);
      scratch.barriers.emplace_back(glm::transpose(glm::mat3(matrix)) * plane.normal, limit);
    }
  }

  [[nodiscard]] bool isBehind(const Scratch& scratch, const TriangleBox& box)
  {
    return std::ranges::any_of(scratch.barriers, [&box](const glm::vec4& barrier)
    {
      const glm::vec3 turned(barrier);

      return glm::dot(glm::max(turned * box.min, turned * box.max), glm::vec3(1.0f)) <= barrier.w;
    });
  }

  [[nodiscard]] std::vector<Contact> contactsOf(Scratch& scratch, const glm::vec3& sweep, Collider& collider)
  {
    std::vector<Contact> contacts;
    for (const auto& group : groupsOf(scratch, sweep, collider.getColliderType() == ColliderType::sphereCollider))
    {
      contacts.push_back(makeContact(group, sweep));
    }

    return contacts;
  }

  [[nodiscard]] bool isTouching(const Scratch& scratch)
  {
    return std::ranges::any_of(scratch.touches, [](const Touch& touch)
    {
      return touch.depth > 0.0f;
    });
  }
}
