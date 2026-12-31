#include <gtest/gtest.h>

#include "objects/components/collisions/TriangleEdges.h"
#include "objects/components/collisions/TriangleMesh.h"

#include <glm/common.hpp>
#include <glm/trigonometric.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <random>
#include <set>
#include <thread>
#include <vector>

namespace {
  using Positions = std::vector<glm::vec3>;
  using Indices = std::vector<uint32_t>;

  // Two triangles sharing the edge from (0,0,0) to (0,0,1), which is edge 0 of the first and edge 0 of the second.
  // The first lies flat and faces up; the second's far side is turned up by the angle, so positive is concave.
  Positions foldedPositions(const float degrees)
  {
    const float angle = glm::radians(degrees);
    return { { 0, 0, 0 }, { 0, 0, 1 }, { 1, 0, 0.5f }, { -std::cos(angle), std::sin(angle), 0.5f } };
  }

  const Indices foldedIndices{ 0, 1, 2, 1, 0, 3 };

  bool sharedEdgeIs(const Positions& positions, const Indices& indices, const uint8_t bit)
  {
    const auto flags = triangleEdgeFlags(positions, indices);
    EXPECT_EQ((flags[0] & bit) != 0, (flags[1] & bit) != 0);
    return (flags[0] & bit) != 0;
  }

  bool sharedEdgeIsOuter(const Positions& positions, const Indices& indices)
  {
    return sharedEdgeIs(positions, indices, outerEdgeBit(0));
  }

  bool sharedEdgeIsConvex(const Positions& positions, const Indices& indices)
  {
    return sharedEdgeIs(positions, indices, convexEdgeBit(0));
  }

  // A flat grid of cells * cells quads in the y = 0 plane, facing up.
  void makeGrid(const uint32_t cells, Positions& positions, Indices& indices)
  {
    for (uint32_t z = 0; z <= cells; ++z)
    {
      for (uint32_t x = 0; x <= cells; ++x)
      {
        positions.emplace_back(static_cast<float>(x), 0.0f, static_cast<float>(z));
      }
    }

    for (uint32_t z = 0; z < cells; ++z)
    {
      for (uint32_t x = 0; x < cells; ++x)
      {
        const uint32_t i = z * (cells + 1) + x;
        const uint32_t next = i + cells + 1;
        indices.insert(indices.end(), { i, next, i + 1, i + 1, next, next + 1 });
      }
    }
  }

  // Whether the edge between two corners of the 3 by 3 grid lies on its outline.
  bool isOnRim(const glm::vec3& a, const glm::vec3& b)
  {
    const auto along = [](const float first, const float second)
    {
      return first == second && (first == 0.0f || first == 3.0f);
    };

    return along(a.x, b.x) || along(a.z, b.z);
  }
}

TEST(TriangleMesh, RefusesGeometryOverTheLimitsOrNotFinite)
{
  const Positions positions{ { 0, 0, 0 }, { 1, 0, 0 }, { 0, 0, 1 } };
  ASSERT_NE(TriangleMesh::create(positions, { 0, 2, 1 }), nullptr);

  EXPECT_EQ(TriangleMesh::create({}, { 0, 2, 1 }), nullptr);
  EXPECT_EQ(TriangleMesh::create(positions, {}), nullptr);
  EXPECT_EQ(TriangleMesh::create(positions, { 0, 2 }), nullptr);
  EXPECT_EQ(TriangleMesh::create(positions, { 0, 2, 1, 0 }), nullptr);
  EXPECT_EQ(TriangleMesh::create(positions, { 0, 2, 3 }), nullptr);

  for (const float bad : { std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity() })
  {
    Positions broken = positions;
    broken[1].y = bad;
    EXPECT_EQ(TriangleMesh::create(broken, { 0, 2, 1 }), nullptr);
  }
}

TEST(TriangleMesh, HoldsExactlyTheLimitAndRefusesOneMore)
{
  Positions positions(maxTriangleMeshVertices, glm::vec3(0));
  positions[1] = { 1, 0, 0 };
  positions[2] = { 0, 0, 1 };
  EXPECT_NE(TriangleMesh::create(positions, { 0, 2, 1 }), nullptr);
  positions.emplace_back(0.0f);
  EXPECT_EQ(TriangleMesh::create(positions, { 0, 2, 1 }), nullptr);

  const Positions triangle{ { 0, 0, 0 }, { 1, 0, 0 }, { 0, 0, 1 } };
  Indices indices;
  for (std::size_t i = 0; i < maxTriangleMeshTriangles; ++i)
  {
    indices.insert(indices.end(), { 0, 2, 1 });
  }
  EXPECT_NE(TriangleMesh::create(triangle, indices), nullptr);
  indices.insert(indices.end(), { 0, 2, 1 });
  EXPECT_EQ(TriangleMesh::create(triangle, indices), nullptr);
}

TEST(TriangleMesh, EqualGeometryIsOneObjectWhileAnyoneHoldsIt)
{
  Positions positions;
  Indices indices;
  makeGrid(4, positions, indices);

  const auto first = TriangleMesh::create(positions, indices);
  EXPECT_EQ(TriangleMesh::create(positions, indices), first);

  Positions moved = positions;
  moved[7].y = 0.25f;
  EXPECT_NE(TriangleMesh::create(moved, indices), first);

  Indices turned = indices;
  std::swap(turned[0], turned[1]);
  EXPECT_NE(TriangleMesh::create(positions, turned), first);

  const std::weak_ptr<const TriangleMesh> watch = TriangleMesh::create(moved, indices);
  EXPECT_TRUE(watch.expired()) << "the cache must not keep a mesh alive";
}

TEST(TriangleMesh, ThreadsCreatingEqualGeometryShareOneMesh)
{
  Positions positions;
  Indices indices;
  makeGrid(40, positions, indices);
  positions[0].y = 0.5f;

  std::vector<std::shared_ptr<const TriangleMesh>> meshes(8);
  std::vector<std::thread> threads;
  for (auto& mesh : meshes)
  {
    threads.emplace_back([&mesh, &positions, &indices]
    {
      mesh = TriangleMesh::create(positions, indices);
      static_cast<void>(mesh->encoded());
    });
  }
  for (auto& thread : threads)
  {
    thread.join();
  }

  for (const auto& mesh : meshes)
  {
    EXPECT_EQ(mesh, meshes.front());
    EXPECT_EQ(mesh->encoded().data(), meshes.front()->encoded().data());
  }
}

TEST(TriangleMesh, ComesBackFromItsBytesAndRefusesAWrongSize)
{
  Positions positions;
  Indices indices;
  makeGrid(2, positions, indices);
  const auto mesh = TriangleMesh::create(positions, indices);

  std::vector<uint8_t> bytes(mesh->positionBytes().begin(), mesh->positionBytes().end());
  bytes.insert(bytes.end(), mesh->indexBytes().begin(), mesh->indexBytes().end());
  EXPECT_EQ(TriangleMesh::fromBytes(positions.size(), mesh->triangleCount(), bytes), mesh);

  EXPECT_EQ(TriangleMesh::fromBytes(positions.size(), mesh->triangleCount() - 1, bytes), nullptr);
  EXPECT_EQ(TriangleMesh::fromBytes(0, mesh->triangleCount(), bytes), nullptr);
  EXPECT_EQ(TriangleMesh::fromBytes(std::numeric_limits<std::size_t>::max(), 1, bytes), nullptr);
}

TEST(TriangleMesh, KeepsTrianglesWithoutAreaButLeavesThemOutOfTheTree)
{
  const Positions positions{ { 0, 0, 0 }, { 1, 0, 0 }, { 0, 0, 1 }, { 2, 0, 0 }, { 50, 50, 50 } };
  // One good triangle, a collinear one and one with a repeated corner.
  const auto mesh = TriangleMesh::create(positions, { 0, 2, 1, 0, 1, 3, 4, 4, 0 });
  ASSERT_NE(mesh, nullptr);
  EXPECT_EQ(mesh->triangleCount(), 3u);
  EXPECT_EQ(mesh->positions().size(), 5u);
  EXPECT_EQ(mesh->tree().bounds().max, glm::vec3(1, 0, 1));

  std::vector<uint32_t> found;
  mesh->tree().forEachOverlapping({ glm::vec3(-100), glm::vec3(100) },
                                  [&found](const uint32_t triangle) { found.push_back(triangle); });
  EXPECT_EQ(found, std::vector<uint32_t>{ 0 });

  const auto nothing = TriangleMesh::create(positions, { 0, 1, 3 });
  ASSERT_NE(nothing, nullptr);
  EXPECT_TRUE(nothing->tree().empty());
}

TEST(TriangleMesh, TheTreeFindsWhatTestingEveryTriangleFinds)
{
  std::mt19937 random(1234);
  std::uniform_real_distribution<float> place(-20.0f, 20.0f);
  std::uniform_real_distribution<float> reach(-1.5f, 1.5f);
  const auto point = [&random](std::uniform_real_distribution<float>& d)
  {
    const float x = d(random);
    const float y = d(random);
    const float z = d(random);
    return glm::vec3(x, y, z);
  };

  Positions positions;
  Indices indices;
  for (uint32_t t = 0; t < 3000; ++t)
  {
    const glm::vec3 corner = point(place);
    positions.insert(positions.end(), { corner, corner + point(reach), corner + point(reach) });
    indices.insert(indices.end(), { 3 * t, 3 * t + 1, 3 * t + 2 });
  }
  const auto mesh = TriangleMesh::create(positions, indices);
  ASSERT_NE(mesh, nullptr);

  std::size_t total = 0;
  for (int query = 0; query < 300; ++query)
  {
    TriangleBox box;
    const glm::vec3 center = point(place);
    box.add(center);
    box.add(center + point(reach) * 3.0f);

    std::set<uint32_t> expected;
    for (uint32_t t = 0; t < 3000; ++t)
    {
      TriangleBox triangle;
      triangle.add(positions[3 * t]);
      triangle.add(positions[3 * t + 1]);
      triangle.add(positions[3 * t + 2]);
      if (triangle.overlaps(box))
      {
        expected.insert(t);
      }
    }

    std::vector<uint32_t> found;
    mesh->tree().forEachOverlapping(box, [&found](const uint32_t t) { found.push_back(t); });
    ASSERT_EQ(std::set<uint32_t>(found.begin(), found.end()), expected) << query;
    ASSERT_EQ(found.size(), expected.size()) << "a triangle was visited twice";
    total += found.size();
  }
  EXPECT_GT(total, 100u);
}

TEST(TriangleTree, ALeafsTrianglesAreVisitedInIndexOrder)
{
  // Scattered, so that the order a split sorts by is not the order of the indices.
  std::mt19937 random(7);
  std::uniform_real_distribution<float> spread(-50.0f, 50.0f);
  Positions positions;
  Indices indices;
  for (uint32_t t = 0; t < 64; ++t)
  {
    const glm::vec3 at(spread(random), spread(random), spread(random));
    positions.insert(positions.end(), { at, at + glm::vec3(1, 0, 0), at + glm::vec3(0, 0, 1) });
    indices.insert(indices.end(), { 3 * t, 3 * t + 1, 3 * t + 2 });
  }
  const auto mesh = TriangleMesh::create(positions, indices);
  ASSERT_NE(mesh, nullptr);

  std::vector<uint32_t> visited;
  mesh->tree().forEachOverlapping(mesh->tree().bounds(), [&visited](const uint32_t t) { visited.push_back(t); });
  ASSERT_EQ(visited.size(), 64u);

  // 64 triangles halve down to leaves of four.
  for (auto leaf = visited.begin(); leaf != visited.end(); leaf += 4)
  {
    EXPECT_TRUE(std::is_sorted(leaf, leaf + 4)) << leaf - visited.begin();
  }
}

TEST(TriangleEdges, OnlyARidgeIsMarkedConvexAndNoSharedEdgeOfAFoldIsOuter)
{
  for (const float degrees : { 0.0f, 30.0f, 150.0f })
  {
    EXPECT_FALSE(sharedEdgeIsConvex(foldedPositions(degrees), foldedIndices)) << degrees;
    EXPECT_FALSE(sharedEdgeIsOuter(foldedPositions(degrees), foldedIndices)) << degrees;
  }
  for (const float degrees : { -1.0f, -6.0f, -90.0f })
  {
    EXPECT_TRUE(sharedEdgeIsConvex(foldedPositions(degrees), foldedIndices)) << degrees;
    EXPECT_FALSE(sharedEdgeIsOuter(foldedPositions(degrees), foldedIndices)) << degrees;
  }
}

TEST(TriangleEdges, ASharedEdgeNamesEachSidesOppositeVertex)
{
  std::vector<uint32_t> opposite;
  const auto flags = triangleEdgeFlags(foldedPositions(-30.0f), foldedIndices, &opposite);
  EXPECT_EQ(opposite, (std::vector<uint32_t>{ 3, noOppositeVertex, noOppositeVertex, 2, noOppositeVertex,
                                              noOppositeVertex }));

  const auto mesh = TriangleMesh::create(foldedPositions(-30.0f), foldedIndices);
  ASSERT_NE(mesh, nullptr);
  EXPECT_EQ(mesh->oppositeVertex(0, 0), 3u);
  EXPECT_EQ(mesh->oppositeVertex(1, 0), 2u);
  EXPECT_EQ(mesh->oppositeVertex(1, 1), noOppositeVertex);
}

TEST(TriangleEdges, ASheetFoldedFlatBackOnItselfHasAnOuterEdge)
{
  const Positions positions{ { 0, 0, 0 }, { 0, 0, 1 }, { 1, 0, 0.5f }, { 2, 0, 0.5f } };

  EXPECT_TRUE(sharedEdgeIsOuter(positions, foldedIndices));
}

TEST(TriangleEdges, AnOpenEdgeAFlippedNeighborAndAThirdTriangleAreOuter)
{
  const auto flat = foldedPositions(0.0f);
  const auto flags = triangleEdgeFlags(flat, foldedIndices);
  EXPECT_NE(flags[0] & outerEdgeBit(1), 0);
  EXPECT_NE(flags[0] & outerEdgeBit(2), 0);
  EXPECT_EQ(flags[0] & outerEdgeBit(0), 0);

  // Concave enough to be inner were the neighbor wound the same way.
  EXPECT_TRUE(sharedEdgeIsOuter(foldedPositions(30.0f), Indices{ 0, 1, 2, 0, 1, 3 }));

  Positions three = flat;
  three.emplace_back(0.0f, 1.0f, 0.5f);
  EXPECT_TRUE(sharedEdgeIsOuter(three, Indices{ 0, 1, 2, 1, 0, 3, 0, 1, 4 }));
}

TEST(TriangleEdges, TheWeldHashSpreadsRoundCoordinatesOverATablesLowBits)
{
  std::set<std::size_t> buckets;
  for (int x = 0; x < 200; ++x)
  {
    for (int z = 0; z < 100; ++z)
    {
      const std::array bits{ std::bit_cast<uint32_t>(static_cast<float>(x)), std::bit_cast<uint32_t>(0.0f),
                             std::bit_cast<uint32_t>(static_cast<float>(z)) };
      buckets.insert(weldHash(bits) & 0xFFFFu);
    }
  }

  // 20,000 keys spread at random would fill about 17,000 of the 65,536.
  EXPECT_GT(buckets.size(), 16500u);
}

TEST(TriangleEdges, VerticesAtTheSamePositionAreWelded)
{
  // The same flat pair with each triangle owning its corners, one of them written as -0.
  const Positions positions{ { 0, 0, 0 }, { 0, 0, 1 }, { 1, 0, 0.5f }, { -0.0f, 0, 1 }, { 0, 0, 0 }, { -1, 0, 0.5f } };

  EXPECT_FALSE(sharedEdgeIsOuter(positions, Indices{ 0, 1, 2, 3, 4, 5 }));
}

TEST(TriangleEdges, OnlyTheRimOfAFlatGridIsOuter)
{
  Positions positions;
  Indices indices;
  makeGrid(3, positions, indices);
  const auto flags = triangleEdgeFlags(positions, indices);

  for (std::size_t t = 0; t < flags.size(); ++t)
  {
    for (uint32_t edge = 0; edge < 3; ++edge)
    {
      const glm::vec3 p = positions[indices[3 * t + edge]];
      const glm::vec3 q = positions[indices[3 * t + (edge + 1) % 3]];
      EXPECT_EQ((flags[t] & outerEdgeBit(edge)) != 0, isOnRim(p, q)) << t << " " << edge;
      EXPECT_EQ(flags[t] & convexEdgeBit(edge), 0) << t << " " << edge;
    }
  }
}

TEST(TriangleEdges, ATriangleWithoutAreaIsAllOuterAndDoesNotSpoilItsNeighbors)
{
  const auto positions = foldedPositions(0.0f);
  const auto flags = triangleEdgeFlags(positions, Indices{ 0, 1, 2, 1, 0, 3, 0, 1, 0 });

  EXPECT_EQ(flags[2], 0x07);
  EXPECT_EQ(flags[0] & outerEdgeBit(0), 0);
}

TEST(TriangleMesh, AnEdgeThatOtherFacesCarryOnFromIsNotOuter)
{
  // A 2 by 1 slab of floor, and beside its long edge two half as long, meeting it where it has no corner.
  Positions positions{ { 0, 0, 0 }, { 2, 0, 0 }, { 0, 0, 1 }, { 0, 0, 0 },  { 1, 0, 0 },
                       { 0, 0, -1 }, { 1, 0, 0 }, { 2, 0, 0 }, { 1, 0, -1 } };
  const Indices indices{ 1, 0, 2, 3, 4, 5, 6, 7, 8 };
  const auto outerEdges = [&indices](const Positions& placed)
  {
    const auto mesh = TriangleMesh::create(placed, indices);
    std::array<bool, 3> outer{};
    for (size_t triangle = 0; triangle < 3; ++triangle)
    {
      outer[triangle] = (mesh->edgeFlags(triangle) & outerEdgeBit(0)) != 0;
    }

    return outer;
  };

  EXPECT_EQ(outerEdges(positions), (std::array<bool, 3>{ false, false, false }));

  // With the second half gone off, the long edge is only half carried on.
  Positions half = positions;
  for (size_t vertex = 6; vertex < 9; ++vertex)
  {
    half[vertex].z -= 5.0f;
  }
  EXPECT_EQ(outerEdges(half), (std::array<bool, 3>{ true, false, true }));

  // A half turned up from the floor does not carry it on either.
  Positions turned = positions;
  turned[8].y = 0.5f;
  EXPECT_EQ(outerEdges(turned), (std::array<bool, 3>{ true, false, true }));
}
