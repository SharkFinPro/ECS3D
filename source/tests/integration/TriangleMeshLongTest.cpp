#include <gtest/gtest.h>

#include "objects/components/collisions/TriangleMesh.h"

#include <glm/vec3.hpp>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace {
  using Positions = std::vector<glm::vec3>;
  using Indices = std::vector<uint32_t>;
}

TEST(TriangleMeshLong, HoldsExactlyTheLimitAndRefusesOneMore)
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
