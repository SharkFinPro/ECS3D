#include <gtest/gtest.h>

#include "StaticMeshQueryTestHelpers.h"

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace {
  using namespace staticMeshFixtures;

  using Triangles = std::vector<std::array<glm::dvec3, 3>>;

  // The shape in terms the loops below read: a box by its axes, or everything within radius of center +- spine.
  struct Body {
    glm::dvec3 center;
    glm::dmat3 turn{ 1 };
    glm::dvec3 half{ 0 };
    glm::dvec3 spine{ 0 };
    double radius = 0.0;
    bool box = false;
  };

  Body bodyOf(const QueryShape& shape)
  {
    Body body{ glm::dvec3(shape.center) };
    body.turn = glm::dmat3(matrixOf({ .rotation = shape.rotation }));
    body.box = shape.kind == QueryShape::Kind::box;
    body.half = glm::dvec3(shape.halfExtents);
    body.radius = shape.radius;
    if (shape.kind == QueryShape::Kind::capsule)
    {
      body.spine = body.turn[1] * static_cast<double>(std::max(shape.halfHeight - shape.radius, 0.0f));
    }

    return body;
  }

  // Whether anything of the triangle is left once it is cut down to the box, grown by grow.
  bool clipsIntoBox(const Body& body, const std::array<glm::dvec3, 3>& triangle, const double grow)
  {
    // Kept, so that the many calls cost no allocation.
    thread_local std::vector<glm::dvec3> loop;
    thread_local std::vector<glm::dvec3> kept;
    if (triangleDistance(body.center, triangle) > glm::length(body.half + std::abs(grow)))
    {
      return false;
    }
    loop.clear();
    const glm::dmat3 back = glm::transpose(body.turn);
    for (const auto& corner : triangle)
    {
      loop.push_back(back * (corner - body.center));
    }
    for (int plane = 0; plane < 6 && !loop.empty(); ++plane)
    {
      const int axis = plane / 2;
      const double sign = plane % 2 == 0 ? 1.0 : -1.0;
      const double limit = body.half[axis] + grow;
      kept.clear();
      for (size_t i = 0; i < loop.size(); ++i)
      {
        const glm::dvec3 current = loop[i];
        const glm::dvec3 next = loop[(i + 1) % loop.size()];
        const double here = limit - sign * current[axis];
        const double there = limit - sign * next[axis];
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

    return !loop.empty();
  }

  // From the triangle to the round shape's surface, negative inside, with the body moved by offset. While that is
  // clearly positive, only a bound under it, which the center alone gives.
  double clearance(const Body& body, const std::array<glm::dvec3, 3>& triangle, const glm::dvec3& offset)
  {
    const glm::dvec3 center = body.center + offset;
    const double fromCenter = triangleDistance(center, triangle);
    if (body.spine == glm::dvec3(0))
    {
      return fromCenter - body.radius;
    }
    if (const double bound = fromCenter - glm::length(body.spine) - body.radius; bound > 0.01)
    {
      return bound;
    }
    double low = -1.0;
    double high = 1.0;
    for (int i = 0; i < 30; ++i)
    {
      const double third = (high - low) / 3.0;
      const bool lower = triangleDistance(center + body.spine * (low + third), triangle)
                         <= triangleDistance(center + body.spine * (high - third), triangle);
      (lower ? high : low) = lower ? high - third : low + third;
    }

    return triangleDistance(center + body.spine * ((low + high) * 0.5), triangle) - body.radius;
  }

  bool touches(const Body& body, const Triangles& triangles, const glm::dvec3& offset, const double grow)
  {
    Body moved = body;
    moved.center += offset;

    return std::ranges::any_of(triangles, [&](const auto& triangle)
    {
      return body.box ? clipsIntoBox(moved, triangle, grow) : clearance(body, triangle, offset) <= grow;
    });
  }

  // Where the value, convex along the cast, is least over [0, limit].
  template <typename Value>
  double lowest(const Value& value, const double limit)
  {
    double low = 0.0;
    double high = limit;
    for (int i = 0; i < 30; ++i)
    {
      const double third = (high - low) / 3.0;
      const bool lower = value(low + third) <= value(high - third);
      (lower ? high : low) = lower ? high - third : low + third;
    }

    return (low + high) * 0.5;
  }

  // Where met turns true between a distance where it is not and one where it is.
  template <typename Met>
  double turn(const Met& met, double without, double with)
  {
    for (int i = 0; i < 20; ++i)
    {
      const double middle = (without + with) * 0.5;
      (met(middle) ? with : without) = middle;
    }

    return with;
  }

  // The stretch of the cast in which the triangle is near enough the body's center to be touched at all.
  std::optional<std::pair<double, double>> window(const Body& body, const std::array<glm::dvec3, 3>& triangle,
                                                  const glm::dvec3& dir, const double limit)
  {
    const double reach = body.box ? glm::length(body.half) : glm::length(body.spine) + body.radius;
    const auto from = [&](const double t) { return triangleDistance(body.center + dir * t, triangle); };
    const auto near = [&](const double t) { return from(t) <= reach + 1e-3; };
    const double closest = lowest(from, limit);
    if (!near(closest))
    {
      return std::nullopt;
    }

    return std::pair{ near(0.0) ? 0.0 : turn(near, 0.0, closest), near(limit) ? limit : turn(near, limit, closest) };
  }

  // Where the body first touches the one triangle from the start of the stretch, if it does before the end. Both step
  // as far as nothing can be met, a box finely where it is close and then narrowing the step down.
  std::optional<double> touchWithin(const Body& body, const std::array<glm::dvec3, 3>& triangle, const glm::dvec3& dir,
                                    const double start, const double end)
  {
    const auto boxMet = [&](const double t)
    {
      Body moved = body;
      moved.center += dir * t;
      return clipsIntoBox(moved, triangle, 0.0);
    };
    for (double t = start, before = start; t <= end;)
    {
      double step = 0.0;
      if (!body.box)
      {
        const double gap = clearance(body, triangle, dir * t);
        if (gap <= 1e-6)
        {
          return t;
        }
        step = std::max(gap, 1e-3);
      }
      else if (boxMet(t))
      {
        return turn(boxMet, before, t);
      }
      else
      {
        const double gap = triangleDistance(body.center + dir * t, triangle) - glm::length(body.half);
        step = std::max(gap, 0.01);
      }
      before = t;
      t += step;
    }

    return std::nullopt;
  }

  // The first distance at which the body touches any triangle.
  std::optional<double> firstTouch(const Body& body, const Triangles& triangles, const glm::dvec3& dir,
                                   const double limit)
  {
    std::optional<double> first;
    for (const auto& triangle : triangles)
    {
      const auto stretch = window(body, triangle, dir, limit);
      if (!stretch)
      {
        continue;
      }
      const auto met = touchWithin(body, triangle, dir, stretch->first,
                                   std::min(stretch->second, first.value_or(limit)));
      first = met ? met : first;
    }

    return first;
  }

  // That the hit is where the shape, moved there, first touches, and its point and normal make sense.
  void expectATouch(const Body& body, const Triangles& triangles, const QueryHit& hit, const glm::vec3& direction)
  {
    const glm::dvec3 moved = glm::dvec3(direction) * static_cast<double>(hit.distance);
    EXPECT_TRUE(touches(body, triangles, moved, 2e-3));
    EXPECT_FALSE(touches(body, triangles, moved - glm::dvec3(direction) * 0.01, -2e-3));
    EXPECT_LT(bruteDistance(triangles, glm::dvec3(hit.point)), 2e-3);
    EXPECT_LT(glm::dot(hit.normal, direction), 0.011f);
    EXPECT_NEAR(glm::length(hit.normal), 1.0f, 1e-3f);
  }

  // Closed with its front outward, about the origin: a tetrahedron, or a lumpy ball with inward edges.
  Geometry closedMesh(Draw& draw, const bool lumpy)
  {
    Geometry result;
    if (!lumpy)
    {
      for (const glm::vec3 corner : { glm::vec3(1, 1, 1), glm::vec3(1, -1, -1), glm::vec3(-1, 1, -1),
                                      glm::vec3(-1, -1, 1) })
      {
        result.positions.push_back(corner * 1.5f + draw.vector(-1.0f, 1.0f));
      }
      result.indices = { 0, 1, 2, 0, 3, 1, 0, 2, 3, 1, 3, 2 };

      return result;
    }

    for (int axis = 0; axis < 3; ++axis)
    {
      for (const float side : { 1.0f, -1.0f })
      {
        glm::vec3 point(0);
        point[axis] = side * draw.between(0.7f, 3.0f);
        result.positions.push_back(point);
      }
    }
    for (uint32_t octant = 0; octant < 8; ++octant)
    {
      const uint32_t x = octant & 1u;
      const uint32_t y = 2u + ((octant >> 1) & 1u);
      const uint32_t z = 4u + ((octant >> 2) & 1u);
      const bool flipped = (x + y + z) % 2 != 0;
      result.indices.insert(result.indices.end(), { x, flipped ? z : y, flipped ? y : z });
    }

    return result;
  }

  // Whether the point is inside the closed mesh: a ray from it leaves through an odd number of faces.
  bool isInside(const Triangles& triangles, const glm::dvec3& point)
  {
    const glm::dvec3 ray(0.5377, 0.7719, 0.3391);
    int crossings = 0;
    for (const auto& [a, b, c] : triangles)
    {
      const glm::dvec3 normal = glm::cross(b - a, c - a);
      const double t = glm::dot(a - point, normal) / glm::dot(ray, normal);
      const glm::dvec3 on = point + ray * t;
      const bool within = glm::dot(glm::cross(b - a, on - a), normal) >= 0.0
                          && glm::dot(glm::cross(c - b, on - b), normal) >= 0.0
                          && glm::dot(glm::cross(a - c, on - c), normal) >= 0.0;
      crossings += t > 0.0 && within ? 1 : 0;
    }

    return crossings % 2 != 0;
  }

  QueryShape randomShape(Draw& draw, const int kind, const glm::vec3& center)
  {
    const glm::vec3 rotation = draw.vector(-180.0f, 180.0f);
    if (kind == 0)
    {
      return sphereShape(center, draw.between(0.1f, 1.5f));
    }
    if (kind == 1)
    {
      return boxShape(center, draw.vector(0.1f, 1.2f), rotation);
    }

    const float radius = draw.between(0.1f, 0.8f);
    const float halfHeight = draw.between(0.0f, 1.5f);

    return capsuleShape(center, radius, halfHeight, rotation);
  }
  // False for a start inside or touching, a miss and a graze, which are left out.
  bool expectMetFromOutside(const fixtures::Scene& scene, const Triangles& triangles, const QueryShape& shape,
                            const glm::vec3& direction)
  {
    const Body body = bodyOf(shape);
    if (isInside(triangles, body.center) || touches(body, triangles, glm::dvec3(0), 1e-3))
    {
      return false;
    }
    const auto expected = firstTouch(body, triangles, glm::dvec3(direction), 14.0);
    if (!expected || !touches(body, triangles, glm::dvec3(direction) * (*expected + 0.05), -5e-3))
    {
      return false;
    }

    SCOPED_TRACE("from " + std::to_string(shape.center.x) + " " + std::to_string(shape.center.y));
    const auto hit = cast(scene, shape, direction, 20.0f);
    EXPECT_TRUE(hit.has_value()) << *expected;
    if (hit)
    {
      EXPECT_LE(hit->distance, *expected + 0.02);
      expectATouch(body, triangles, *hit, direction);
    }

    return true;
  }

  // Casts every kind of shape from outside random closed meshes of one sort; returns how many met a mesh.
  int castFromOutside(const bool lumpy, const uint32_t seed)
  {
    Draw draw{ std::mt19937(seed) };
    int met = 0;
    for (int round = 0; round < 50; ++round)
    {
      const auto scene = fixtures::makeScene();
      const Geometry geometry = closedMesh(draw, lumpy);
      addMesh(scene, geometry);
      const Triangles triangles = worldTriangles(geometry, {});
      for (int query = 0; query < 12; ++query)
      {
        const glm::vec3 start = glm::normalize(draw.vector(-1.0f, 1.0f)) * 7.0f;
        const glm::vec3 direction = glm::normalize(draw.vector(-2.0f, 2.0f) - start);
        const QueryShape shape = randomShape(draw, query % 3, start);
        met += expectMetFromOutside(scene, triangles, shape, direction) ? 1 : 0;
      }
    }

    return met;
  }

}

TEST(StaticMeshShapeQueryTest, RandomOverlapsAgreeWithALoopOverEveryTriangle)
{
  Draw draw{ std::mt19937(11u) };
  int hits = 0;
  for (int round = 0; round < 40; ++round)
  {
    const auto scene = fixtures::makeScene();
    const Geometry geometry = soup(30, draw);
    const Placing placing = randomPlacing(draw);
    addMesh(scene, geometry, placing);
    const Triangles triangles = worldTriangles(geometry, placing);
    for (int query = 0; query < 30; ++query)
    {
      const glm::dvec3 near = triangles[draw.engine() % triangles.size()][0];
      const QueryShape shape = randomShape(draw, query % 3, glm::vec3(near) + draw.vector(-2.0f, 2.0f));
      const Body body = bodyOf(shape);
      const bool surely = touches(body, triangles, glm::dvec3(0), -1e-3);
      const bool possibly = touches(body, triangles, glm::dvec3(0), 1e-3);
      const bool found = !overlapping(scene, shape).empty();
      EXPECT_TRUE(!surely || found) << round << " " << query;
      EXPECT_TRUE(possibly || !found) << round << " " << query;
      hits += found ? 1 : 0;
    }
  }
  EXPECT_GT(hits, 200);
  EXPECT_LT(hits, 1000);
}

TEST(StaticMeshShapeQueryTest, RandomCastsOntoABumpyMeshStopWhereSteppingDoes)
{
  Draw draw{ std::mt19937(12u) };
  int hits = 0;
  for (int round = 0; round < 6; ++round)
  {
    const auto scene = fixtures::makeScene();
    const Geometry geometry = grid(6, draw, 1.0f);
    const Placing placing = randomPlacing(draw);
    addMesh(scene, geometry, placing);
    const Triangles triangles = worldTriangles(geometry, placing);
    const glm::dmat4 matrix = matrixOf(placing);
    const auto placed = [&](const glm::vec3& local) { return glm::vec3(matrix * glm::dvec4(local, 1.0)); };
    // The front is the side the mesh's own y points to.
    const glm::dvec3 across = glm::cross(glm::dvec3(matrix[2]), glm::dvec3(matrix[0]));
    const glm::vec3 front = glm::normalize(glm::vec3(across))
                            * (glm::dot(across, glm::dvec3(matrix[1])) < 0.0 ? -1.0f : 1.0f);
    for (int query = 0; query < 15; ++query)
    {
      const glm::vec3 over = placed({ draw.between(1, 5), 0.5f, draw.between(1, 5) });
      const glm::vec3 aim = placed({ draw.between(1, 5), 0.5f, draw.between(1, 5) });
      const float height = 3.0f * std::abs(placing.scale.y) + 4.0f;
      const glm::vec3 start = over + front * height;
      const glm::vec3 direction = glm::normalize(aim - start);
      const QueryShape shape = randomShape(draw, query % 3, start);
      const Body body = bodyOf(shape);
      if (touches(body, triangles, glm::dvec3(0), 1e-3))
      {
        continue;
      }
      SCOPED_TRACE(std::to_string(round) + " " + std::to_string(query));
      const auto hit = cast(scene, shape, direction, 40.0f);
      const auto expected = firstTouch(body, triangles, glm::dvec3(direction), 40.0);
      if (expected)
      {
        ASSERT_TRUE(hit.has_value()) << *expected;
        EXPECT_LE(hit->distance, *expected + 0.02);
      }
      if (hit)
      {
        ++hits;
        expectATouch(body, triangles, *hit, direction);
      }
    }
  }
  EXPECT_GT(hits, 50);
}

TEST(StaticMeshShapeQueryTest, NoCastFromOutsideATetrahedronIsLost)
{
  EXPECT_GT(castFromOutside(false, 13u), 250);
}

TEST(StaticMeshShapeQueryTest, NoCastFromOutsideALumpyMeshIsLost)
{
  EXPECT_GT(castFromOutside(true, 14u), 250);
}
