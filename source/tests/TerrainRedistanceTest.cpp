#include <gtest/gtest.h>

#include "terrain/TerrainChunk.h"
#include "terrain/TerrainGenerators.h"
#include "terrain/TerrainOps.h"
#include "terrain/TerrainTypes.h"
#include "terrain/TerrainVolume.h"
#include "TerrainRedistanceFixtures.h"

#include <glm/vec3.hpp>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <vector>

namespace {
  using namespace terrainRedistanceFixtures;

  const terrain::SampleBox flattenBox{ { 10, -4, 10 }, { 40, 24, 40 } };

  terrain::TerrainVolume flatGround(const float groundHeight = 11.0f)
  {
    terrain::TerrainVolume volume(voxel);
    terrain::commit(volume, terrain::fillFlat(volume, { 64, 64 }, groundHeight, 20.0f, 1));
    return volume;
  }

  terrain::TerrainVolume rampGround()
  {
    std::vector<uint16_t> pixels(64 * 64);

    for (int v = 0; v < 64; ++v)
    {
      for (int u = 0; u < 64; ++u)
      {
        pixels[static_cast<size_t>(v * 64 + u)] = static_cast<uint16_t>(100 * u);
      }
    }

    terrain::TerrainVolume volume(voxel);
    terrain::commit(volume, terrain::fillFromHeightmap(volume, { pixels, 64, 64 }, 655.35f, 10.0f, 1));
    return volume;
  }

  void expectColumnsKeepSurfaceAndSlope(terrain::TerrainVolume& volume, const float slopeTolerance)
  {
    flatten(volume, flattenBox);
    const terrain::TerrainVolume flattened = volume;

    const auto edits = terrain::redistance(volume, flattenBox);
    ASSERT_FALSE(edits.empty());
    terrain::commit(volume, edits);

    for (int x = 14; x <= 36; x += 4)
    {
      for (int z = 14; z <= 36; z += 4)
      {
        expectRayKeepsSurfaceAndSlope(flattened, volume, { static_cast<float>(x), 20.0f, static_cast<float>(z) },
                                      { 0.0f, -1.0f, 0.0f }, 20.0f, slopeTolerance);
      }
    }

    expectFrozenAndOutsideUnchanged(flattened, volume, flattenBox);
  }
}

TEST(TerrainRedistanceTest, FlatGroundKeepsItsSurfaceAndRegainsUnitSlope)
{
  auto volume = flatGround();
  expectColumnsKeepSurfaceAndSlope(volume, 0.05f);
}

TEST(TerrainRedistanceTest, RampKeepsItsSurfaceAndRegainsUnitSlope)
{
  // The first free row beside the frozen 0.4-scaled samples is steeper than 1, so the ramp needs a looser bound.
  auto volume = rampGround();
  expectColumnsKeepSurfaceAndSlope(volume, 0.15f);
}

TEST(TerrainRedistanceTest, AnAlreadyDistanceFieldIsNearlyUnchanged)
{
  auto volume = flatGround();
  const terrain::TerrainVolume original = volume;
  const auto edits = terrain::redistance(volume, flattenBox);
  terrain::commit(volume, edits);

  int maxStep = 0;

  for (int z = flattenBox.min.z; z < flattenBox.max.z; ++z)
  {
    for (int y = flattenBox.min.y; y < flattenBox.max.y; ++y)
    {
      for (int x = flattenBox.min.x; x < flattenBox.max.x; ++x)
      {
        maxStep = std::max(maxStep, std::abs(volume.distanceAtSample({ x, y, z }) -
                                             original.distanceAtSample({ x, y, z })));
      }
    }
  }

  EXPECT_LE(maxStep, 2);
  EXPECT_TRUE(edits.empty());

  auto flattened = flatGround();
  flatten(flattened, flattenBox);
  EXPECT_FALSE(terrain::redistance(flattened, flattenBox).empty());
}

TEST(TerrainRedistanceTest, AnExactZeroSampleStaysZeroAndFreezesTheSignChange)
{
  auto volume = flatGround(10.0f);
  ASSERT_EQ(volume.distanceAtSample({ 20, 4, 20 }), 0);
  flatten(volume, flattenBox);
  const terrain::TerrainVolume flattened = volume;

  const auto edits = terrain::redistance(volume, flattenBox);
  ASSERT_FALSE(edits.empty());
  terrain::commit(volume, edits);

  for (const int y : { 3, 4 })
  {
    EXPECT_EQ(volume.distanceAtSample({ 20, y, 20 }), flattened.distanceAtSample({ 20, y, 20 })) << y;
  }

  EXPECT_EQ(volume.distanceAtSample({ 20, 4, 20 }), 0);
  EXPECT_EQ(volume.distanceAtSample({ 20, 5, 20 }), terrain::encodeDistance(1.0f));
  EXPECT_NE(volume.distanceAtSample({ 20, 5, 20 }), flattened.distanceAtSample({ 20, 5, 20 }));
}

TEST(TerrainRedistanceTest, WorksAcrossNegativeChunkCoordinates)
{
  terrain::TerrainVolume volume(voxel);
  const terrain::SampleBox fillBox{ { -40, -20, -40 }, { 10, 12, 10 } };
  terrain::commit(volume, terrain::editSamples(volume, fillBox,
                                               [](const glm::ivec3 sample, int16_t& distance, uint8_t& material)
  {
    distance = terrain::encodeDistance(static_cast<float>(sample.y) - 3.3f);
    material = 1;
  }));

  const terrain::SampleBox box{ { -30, -8, -30 }, { 0, 10, 0 } };
  flatten(volume, box);
  const int16_t frozenAbove = volume.distanceAtSample({ -10, 4, -10 });

  const auto edits = terrain::redistance(volume, box);
  ASSERT_FALSE(edits.empty());
  EXPECT_TRUE(std::ranges::any_of(edits, [](const auto& edit)
  {
    return edit.first.x < 0 && edit.first.z < 0;
  }));
  terrain::commit(volume, edits);

  EXPECT_EQ(volume.distanceAtSample({ -10, 4, -10 }), frozenAbove);
  EXPECT_NEAR(terrain::decodeDistance(volume.distanceAtSample({ -10, 6, -10 })),
              terrain::decodeDistance(frozenAbove) + 2.0f, 2e-3f);
}

TEST(TerrainRedistanceTest, RefusesEmptyAndOverCapBoxesButAcceptsAValidOne)
{
  auto volume = flatGround();
  flatten(volume, flattenBox);

  EXPECT_FALSE(terrain::redistance(volume, flattenBox).empty());
  EXPECT_TRUE(terrain::redistance(volume, { { 5, 5, 5 }, { 5, 9, 9 } }).empty());
  EXPECT_TRUE(terrain::redistance(volume, { { 0, 0, 0 }, { 32 * 200, 32, 32 * 100 } }).empty());
  EXPECT_TRUE(terrain::redistance(volume, { { 0, 0, 0 }, { 300, 300, 300 } }).empty());
}

TEST(TerrainRedistanceTest, AGrownGridExactlyAtTheCapIsAcceptedAndOneMoreIsRefused)
{
  static_assert(terrain::maxRedistanceSamples == 160ll * 160ll * 160ll);

  auto volume = flatGround();
  flatten(volume, flattenBox);

  const terrain::SampleBox atCap{ { 0, -70, 0 }, { 158, 88, 158 } };
  const terrain::SampleBox overCap{ { 0, -70, 0 }, { 159, 88, 158 } };

  EXPECT_FALSE(terrain::redistance(volume, atCap).empty());
  EXPECT_TRUE(terrain::redistance(volume, overCap).empty());
}

TEST(TerrainRedistanceTest, NeverMutatesTheInputVolume)
{
  auto volume = flatGround();
  flatten(volume, flattenBox);

  const auto before = volume.snapshotChunks();
  std::vector<uint64_t> hashes;

  for (const auto& entry : before)
  {
    hashes.push_back(entry.second->hash());
  }

  const auto edits = terrain::redistance(volume, flattenBox);
  ASSERT_FALSE(edits.empty());

  ASSERT_EQ(volume.chunks().size(), before.size());
  size_t index = 0;

  for (const auto& entry : before)
  {
    EXPECT_EQ(volume.chunk(entry.first), entry.second);
    EXPECT_EQ(entry.second->hash(), hashes[index++]);
  }
}
