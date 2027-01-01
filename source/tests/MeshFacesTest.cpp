#include <gtest/gtest.h>

#include "MeshGeometry.h"
#include "objects/components/collisions/TriangleEdges.h"
#include "objects/components/collisions/TriangleMesh.h"

#include <glm/geometric.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <memory>
#include <random>

// The faces a mesh is queried as do not depend on how a plane is cut into triangles.
namespace {
  using meshFixtures::Geometry;

  constexpr float half = 4.0f;

  [[nodiscard]] std::shared_ptr<const TriangleMesh> built(const Geometry& geometry)
  {
    return TriangleMesh::create(geometry.positions, geometry.indices);
  }

  [[nodiscard]] Geometry floorCut(const int across, const int over, const float jitter = 0.0f)
  {
    Geometry g;
    g.sheet({ -half, 0, -half }, { 0, 0, 2 * half }, { 2 * half, 0, 0 }, across, over, jitter);

    return g;
  }

  // The same floor with a square hole in its middle, each cell of side 2 * half / cuts.
  [[nodiscard]] Geometry holedFloor(const int cuts)
  {
    Geometry g;
    const int quarter = cuts / 4;
    const float cell = 2 * half / static_cast<float>(cuts);
    for (int i = 0; i < cuts; ++i)
    {
      for (int j = 0; j < cuts; ++j)
      {
        const bool hole = i >= quarter && i < cuts - quarter && j >= quarter && j < cuts - quarter;
        if (!hole)
        {
          g.sheet({ -half + cell * static_cast<float>(i), 0, -half + cell * static_cast<float>(j) }, { 0, 0, cell },
                  { cell, 0, 0 });
        }
      }
    }

    return g;
  }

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
    const auto mesh = built(geometry);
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

TEST(MeshFaces, AFloorCutAnyWayIsOneFace)
{
  Geometry shuffled = floorCut(30, 20, 0.6f);
  shuffled.shuffle(3);
  for (const Geometry& geometry : { floorCut(1, 1), floorCut(7, 7), floorCut(50, 50), shuffled })
  {
    const auto mesh = built(geometry);
    ASSERT_EQ(mesh->faces().size(), 1u);
    EXPECT_EQ(mesh->faces().cornersOf(0).size(), 4u);
  }
}

TEST(MeshFaces, APlaneThatIsNotConvexBecomesAFewFaces)
{
  EXPECT_EQ(built(holedFloor(32))->faces().size(), 4u);
}

TEST(MeshFaces, CopiesOfATriangleAreOneFace)
{
  Geometry g;
  for (int i = 0; i < 200; ++i)
  {
    g.triangle({ -1, 0, -1 }, { 0, 0, 1 }, { 1, 0, -1 });
  }

  EXPECT_EQ(built(g)->faces().size(), 1u);
}

TEST(MeshFaces, ATiltedSheetFarFromItsOriginIsStillOneFace)
{
  Geometry g;
  g.sheet({ 1000, 1000, 1000 }, { 0.3f, 0.7f, 8 }, { 8, 1.1f, -0.4f }, 40, 40);

  EXPECT_EQ(built(g)->faces().size(), 1u);
}

TEST(MeshFaces, ATJunctionFarFromTheOriginIsStillOneFace)
{
  const glm::vec3 origin(10000, 10000, 10000);
  const glm::vec3 along(0.8f, 0.1f, 0);
  const glm::vec3 up(0, 0.05f, -0.8f);
  Geometry g;
  // One rectangle against two that meet halfway along its side, with no corner of its own there.
  g.sheet(origin, along, up);
  g.sheet(origin + along, along, up * 0.5f);
  g.sheet(origin + along + up * 0.5f, along, up * 0.5f);

  EXPECT_EQ(built(g)->faces().size(), 1u);
}

// A rim that no side of a face runs along would stop nothing that reaches it.
TEST(MeshFaces, EveryRimOfAFloorWithTJunctionsStaysOnAFace)
{
  for (uint32_t seed = 2000; seed < 2500; ++seed)
  {
    EXPECT_EQ(lostRims(unevenlyCutFloor(seed)), 0) << "seed " << seed;
  }
}
