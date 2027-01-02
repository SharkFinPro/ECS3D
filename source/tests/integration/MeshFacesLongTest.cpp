#include <gtest/gtest.h>

#include "MeshGeometry.h"
#include "objects/components/collisions/TriangleEdges.h"
#include "objects/components/collisions/TriangleMesh.h"

#include <glm/geometric.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <cstdint>
#include <random>

namespace {
  using meshFixtures::Geometry;

  // A square cell of a floor, sometimes cut into four smaller ones, which leaves T-junctions beside it.
  void cutCell(Geometry& g, std::mt19937& engine, const glm::vec3& low, const float side, const int depth)
  {
    if (depth > 0 && engine() % 4 == 0)
    {
      const float middle = side / 2;
      for (const auto& offset : { glm::vec3(0), glm::vec3(middle, 0, 0), glm::vec3(0, 0, middle),
                                  glm::vec3(middle, 0, middle) })
      {
        cutCell(g, engine, low + offset, middle, depth - 1);
      }

      return;
    }

    const glm::vec3 a = low;
    const glm::vec3 b = low + glm::vec3(0, 0, side);
    const glm::vec3 c = low + glm::vec3(side, 0, side);
    const glm::vec3 d = low + glm::vec3(side, 0, 0);
    if (engine() % 2 == 0)
    {
      g.triangle(a, b, c);
      g.triangle(a, c, d);
    }
    else
    {
      g.triangle(a, b, d);
      g.triangle(b, c, d);
    }
  }

  [[nodiscard]] Geometry unevenlyCutFloor(const uint32_t seed)
  {
    std::mt19937 engine(seed);
    Geometry g;
    const int cells = 2 + static_cast<int>(engine() % 6);
    for (int z = 0; z < cells; ++z)
    {
      for (int x = 0; x < cells; ++x)
      {
        cutCell(g, engine, { static_cast<float>(x), 0, static_cast<float>(z) }, 1.0f, 2);
      }
    }

    const auto yaw = static_cast<float>(engine() % 6283) / 1000.0f;
    const glm::mat4 turn = glm::rotate(glm::mat4(1.0f), yaw, { 0, 1, 0 });
    const glm::vec3 offset(static_cast<float>(engine() % 21) - 10, -4, static_cast<float>(engine() % 21) - 10);
    for (auto& position : g.positions)
    {
      position = glm::vec3(turn * glm::vec4(position, 1.0f)) + offset;
    }

    return g;
  }

  // Whether a face side marked as a rim runs through the point.
  [[nodiscard]] bool isOnARim(const MeshFaces& faces, const glm::vec3& point)
  {
    for (std::size_t face = 0; face < faces.size(); ++face)
    {
      const auto corners = faces.cornersOf(face);
      for (std::size_t i = 0; i < corners.size(); ++i)
      {
        const glm::vec3 along = corners[(i + 1) % corners.size()] - corners[i];
        const float at = std::clamp(glm::dot(point - corners[i], along) / glm::dot(along, along), 0.0f, 1.0f);
        if ((faces.edgesOf(face)[i].flags & outerEdgeBit(0)) != 0 &&
            glm::distance(point, corners[i] + along * at) < 0.01f)
        {
          return true;
        }
      }
    }

    return false;
  }

  // The rim edges of the triangles that no face has a rim side along.
  [[nodiscard]] int lostRims(const Geometry& geometry)
  {
    const auto mesh = TriangleMesh::create(geometry.positions, geometry.indices);
    int lost = 0;
    for (uint32_t t = 0; t < mesh->triangleCount(); ++t)
    {
      for (uint32_t side = 0; side < 3; ++side)
      {
        const auto& a = mesh->positions()[mesh->indices()[3 * t + side]];
        const auto& b = mesh->positions()[mesh->indices()[3 * t + (side + 1) % 3]];
        const bool rim = (mesh->edgeFlags(t) & outerEdgeBit(side)) != 0;
        lost += rim && !isOnARim(mesh->faces(), glm::mix(a, b, 0.37f)) ? 1 : 0;
      }
    }

    return lost;
  }
}

// A rim that no side of a face runs along would stop nothing that reaches it.
TEST(MeshFacesLong, EveryRimOfAFloorWithTJunctionsStaysOnAFace)
{
  for (uint32_t seed = 2000; seed < 2500; ++seed)
  {
    EXPECT_EQ(lostRims(unevenlyCutFloor(seed)), 0) << "seed " << seed;
  }
}
