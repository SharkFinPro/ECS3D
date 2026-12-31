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
    std::vector<glm::dvec3> loop;
    for (const auto& corner : triangle)
    {
      loop.push_back(glm::transpose(body.turn) * (corner - body.center));
    }
    for (int plane = 0; plane < 6 && !loop.empty(); ++plane)
    {
      const int axis = plane / 2;
      const double sign = plane % 2 == 0 ? 1.0 : -1.0;
      const double limit = body.half[axis] + grow;
      std::vector<glm::dvec3> kept;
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
      loop = kept;
    }

    return !loop.empty();
  }

  // From the triangle to the round shape's surface, negative inside, with the body moved by offset.
  double clearance(const Body& body, const std::array<glm::dvec3, 3>& triangle, const glm::dvec3& offset)
  {
    const Triangles one{ triangle };
    double low = -1.0;
    double high = 1.0;
    for (int i = 0; i < 40 && body.spine != glm::dvec3(0); ++i)
    {
      const double third = (high - low) / 3.0;
      const bool lower = bruteDistance(one, body.center + offset + body.spine * (low + third))
                         <= bruteDistance(one, body.center + offset + body.spine * (high - third));
      (lower ? high : low) = lower ? high - third : low + third;
    }
    const double along = body.spine == glm::dvec3(0) ? 0.0 : (low + high) * 0.5;

    return bruteDistance(one, body.center + offset + body.spine * along) - body.radius;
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

  // The first distance at which the body touches, found by stepping: as far as nothing can be met for a round shape.
  std::optional<double> firstTouch(const Body& body, const Triangles& triangles, const glm::dvec3& dir,
                                   const double limit)
  {
    double before = 0.0;
    for (double t = 0.0; t <= limit;)
    {
      double step = 0.01;
      bool met = false;
      if (body.box)
      {
        met = touches(body, triangles, dir * t, 0.0);
      }
      else
      {
        double nearest = std::numeric_limits<double>::max();
        for (const auto& triangle : triangles)
        {
          nearest = std::min(nearest, clearance(body, triangle, dir * t));
        }
        met = nearest <= 1e-6;
        step = std::max(nearest, 1e-3);
      }
      if (met)
      {
        return body.box ? before : t;
      }
      before = t;
      t += step;
    }

    return std::nullopt;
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
  for (int round = 0; round < 12; ++round)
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
  EXPECT_GT(hits, 100);
}
