#include <gtest/gtest.h>

#include "MeshGeometry.h"
#include "objects/components/collisions/TriangleMesh.h"

#include <glm/vec3.hpp>
#include <memory>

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
