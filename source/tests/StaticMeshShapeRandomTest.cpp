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
    // Kept, so that the many calls cost no allocation.
    thread_local std::vector<glm::dvec3> loop;
    thread_local std::vector<glm::dvec3> kept;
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
    for (int i = 0; i < 40; ++i)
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
