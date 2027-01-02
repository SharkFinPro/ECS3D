#include <gtest/gtest.h>

#include "TerrainRaycastFixtures.h"
#include "terrain/TerrainRaycast.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <vector>

namespace {
  using namespace terrainRaycastFixtures;

  struct LastLayerCase
  {
    int rayAxis;
    float raySign;
    int layerAxis;
  };
  glm::vec3 withAxes(const int firstAxis, const float first, const int secondAxis, const float second,
                     const int thirdAxis, const float third)
  {
    glm::vec3 value(0.0f);
    value[firstAxis] = first;
    value[secondAxis] = second;
    value[thirdAxis] = third;
    return value;
  }
}

class TerrainRaycastLastLayerTest : public ::testing::TestWithParam<LastLayerCase> {};

TEST_P(TerrainRaycastLastLayerTest, SurfaceReachedAlongAbsentChunkLastLayerIsHit)
{
  // The ray runs inside absent chunk (0, 0, 0) along its last sample layer of layerAxis, where every cell reaches into
  // the solid box of the neighbor chunk one step along layerAxis. Skipping any cell of that layer would miss it.
  const auto [rayAxis, raySign, layerAxis] = GetParam();
  const int otherAxis = 3 - rayAxis - layerAxis;
  const glm::vec3 boxCenter = withAxes(layerAxis, 43.0f, rayAxis, 10.0f, otherAxis, 15.0f);
  const glm::vec3 boxHalf = withAxes(layerAxis, 17.0f, rayAxis, 5.0f, otherAxis, 10.0f);
  const Field box = [=](const glm::vec3 p) {
    const glm::vec3 d = glm::abs(p - boxCenter) - boxHalf;
    return glm::length(glm::max(d, glm::vec3(0.0f))) + std::min(std::max(d.x, std::max(d.y, d.z)), 0.0f);
  };

  glm::ivec3 offset(0);
  offset[layerAxis] = 1;
  const terrain::ChunkCoord neighbor{ offset.x, offset.y, offset.z };
  terrain::TerrainVolume volume(1.0f);
  const std::vector<terrain::ChunkCoord> coords = { neighbor };
  fillChunks(volume, box, coords);
  ASSERT_EQ(volume.chunk({ 0, 0, 0 }), nullptr);
  ASSERT_NE(volume.chunk(neighbor), nullptr);

  const float startAlong = raySign > 0.0f ? 0.5f : 25.5f;
  const glm::vec3 origin = withAxes(rayAxis, startAlong, layerAxis, 31.5f, otherAxis, 15.0f);
  const glm::vec3 direction = withAxes(rayAxis, raySign, layerAxis, 0.0f, otherAxis, 0.0f);

  const auto hit = terrain::raycast(volume, origin, direction, 100.0f);

  ASSERT_TRUE(hit.has_value());
  // Halfway into the cell the trilinear value is (4 + depth of the box sample) / 2, which crosses zero 4 voxels deep.
  const float expectedAlong = raySign > 0.0f ? 9.0f : 11.0f;
  EXPECT_NEAR(hit->point[rayAxis], expectedAlong, 0.05f);
  EXPECT_NEAR(hit->point[layerAxis], 31.5f, 1.0e-3f);
  EXPECT_LT(hit->normal[layerAxis], -0.99f);
}

INSTANTIATE_TEST_SUITE_P(TerrainRaycastAxes, TerrainRaycastLastLayerTest,
                         ::testing::Values(LastLayerCase{ 0, 1.0f, 1 }, LastLayerCase{ 0, -1.0f, 2 },
                                           LastLayerCase{ 1, 1.0f, 2 }, LastLayerCase{ 1, -1.0f, 0 },
                                           LastLayerCase{ 2, 1.0f, 0 }, LastLayerCase{ 2, -1.0f, 1 }));
