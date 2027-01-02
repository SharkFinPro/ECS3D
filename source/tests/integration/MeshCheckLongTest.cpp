#include <gtest/gtest.h>

#include "MeshCheckFixtures.h"
#include <glm/vec3.hpp>
#include <cstdint>

namespace {
  using meshCheckFixtures::Mesh;
}

// Right-angled corners, each half without its slanted face (a sheet) and half without a side face (a hole).
TEST(MeshCheckLongTest, ManySmallOpenPartsAreEachJudged)
{
  constexpr uint32_t parts = 50000;
  Mesh mesh;
  for (uint32_t i = 0; i < parts; ++i)
  {
    const glm::vec3 o(static_cast<float>(i % 200) * 2.0f, static_cast<float>(i / 200) * 2.0f, 0.0f);
    mesh.positions.insert(mesh.positions.end(),
                          { o, o + glm::vec3(1, 0, 0), o + glm::vec3(0, 1, 0), o + glm::vec3(0, 0, 1) });
    const uint32_t b = i * 4;
    if (i % 2 == 0)
    {
      mesh.indices.insert(mesh.indices.end(), { b, b + 2, b + 1, b, b + 1, b + 3, b, b + 3, b + 2 });
    }
    else
    {
      mesh.indices.insert(mesh.indices.end(), { b, b + 1, b + 3, b, b + 3, b + 2, b + 1, b + 2, b + 3 });
    }
  }

  ASSERT_LE(mesh.indices.size() / 3, meshCheck::maxTriangles);
  EXPECT_EQ(mesh.check().openEdges, parts / 2 * 3);
}
