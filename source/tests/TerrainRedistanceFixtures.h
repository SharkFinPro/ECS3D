#ifndef TERRAINREDISTANCEFIXTURES_H
#define TERRAINREDISTANCEFIXTURES_H

#include "terrain/TerrainOps.h"
#include "terrain/TerrainSampling.h"
#include "terrain/TerrainTypes.h"
#include "terrain/TerrainVolume.h"

#include <gtest/gtest.h>
#include <glm/geometric.hpp>
#include <glm/vector_relational.hpp>
#include <glm/vec3.hpp>
#include <cmath>
#include <cstdint>
#include <limits>

namespace terrainRedistanceFixtures {
  inline constexpr float voxel = 2.5f;

  inline void flatten(terrain::TerrainVolume& volume, const terrain::SampleBox& box)
  {
    const auto edits = terrain::editSamples(volume, box, [](glm::ivec3, int16_t& distance, uint8_t&)
    {
      distance = static_cast<int16_t>(std::lround(static_cast<float>(distance) * 0.4f));
    });
    ASSERT_FALSE(edits.empty());
    terrain::commit(volume, edits);
  }

  inline bool isInside(const int16_t distance)
  {
    return distance < 0;
  }

  // Distance t along the ray (in voxels) of the first zero crossing within maxT, or NaN.
  inline float crossing(const terrain::TerrainVolume& volume, const glm::vec3 origin, const glm::vec3 direction,
                 const float maxT)
  {
    terrain::Sampler sampler(volume);
    const auto at = [&](const float t)
    {
      return sampler.distance((origin + direction * t) * voxel);
    };

    for (float t = 0.05f; t < maxT; t += 0.05f)
    {
      if (at(t) < 0.0f)
      {
        float low = t - 0.05f;
        float high = t;

        for (int i = 0; i < 40; ++i)
        {
          const float mid = 0.5f * (low + high);
          (at(mid) < 0.0f ? high : low) = mid;
        }

        return 0.5f * (low + high);
      }
    }

    return std::numeric_limits<float>::quiet_NaN();
  }

  inline void expectRayKeepsSurfaceAndSlope(const terrain::TerrainVolume& flattened,
                                            const terrain::TerrainVolume& result,
                                            const glm::vec3 origin, const glm::vec3 direction, const float maxT,
                                            const float slopeTolerance)
  {
    const float surfaceBefore = crossing(flattened, origin, direction, maxT);
    const float surfaceAfter = crossing(result, origin, direction, maxT);
    ASSERT_FALSE(std::isnan(surfaceBefore));
    EXPECT_NEAR(surfaceBefore, surfaceAfter, 1e-3f);

    terrain::Sampler before(flattened);
    terrain::Sampler after(result);

    for (const float offset : { 2.0f, -2.0f })
    {
      const glm::vec3 point = (origin + direction * (surfaceBefore + offset)) * voxel;
      EXPECT_NEAR(glm::length(before.gradient(point)) * voxel, 0.4f, 0.1f);
      EXPECT_NEAR(glm::length(after.gradient(point)) * voxel, 1.0f, slopeTolerance);
    }
  }

  inline bool contains(const terrain::SampleBox& box, const glm::ivec3 sample)
  {
    return glm::all(glm::greaterThanEqual(sample, box.min)) && glm::all(glm::lessThan(sample, box.max));
  }

  inline bool touchesSurface(const terrain::TerrainVolume& volume, const glm::ivec3 sample)
  {
    const int16_t distance = volume.distanceAtSample(sample);
    bool touches = distance == 0;

    for (int dz = -1; dz <= 1; ++dz)
    {
      for (int dy = -1; dy <= 1; ++dy)
      {
        for (int dx = -1; dx <= 1; ++dx)
        {
          touches = touches || isInside(volume.distanceAtSample(sample + glm::ivec3(dx, dy, dz))) != isInside(distance);
        }
      }
    }

    return touches;
  }

  // Returns whether the sample is one redistance must hold fixed.
  inline bool expectSampleKept(const terrain::TerrainVolume& flattened, const terrain::TerrainVolume& result,
                        const terrain::SampleBox& box, const glm::ivec3 sample)
  {
    const int16_t old = flattened.distanceAtSample(sample);
    const int16_t now = result.distanceAtSample(sample);
    EXPECT_EQ(isInside(old), isInside(now));

    const bool held = !contains(box, sample) || touchesSurface(flattened, sample);

    if (held)
    {
      EXPECT_EQ(old, now);
    }

    return held && contains(box, sample);
  }

  // Every sample in the chunks the box touches, including the margin and everything outside the box, keeps its sign;
  // samples outside the box are unchanged; samples next to the surface keep their exact value.
  inline void expectFrozenAndOutsideUnchanged(const terrain::TerrainVolume& flattened,
                                              const terrain::TerrainVolume& result,
                                              const terrain::SampleBox& box)
  {
    int frozen = 0;

    for (const auto coord : terrain::chunksTouched(box))
    {
      const glm::ivec3 origin = terrain::chunkOrigin(coord);

      for (int z = origin.z; z < origin.z + terrain::chunkSize; ++z)
      {
        for (int y = origin.y; y < origin.y + terrain::chunkSize; ++y)
        {
          for (int x = origin.x; x < origin.x + terrain::chunkSize; ++x)
          {
            frozen += expectSampleKept(flattened, result, box, { x, y, z }) ? 1 : 0;
          }
        }
      }
    }

    EXPECT_GT(frozen, 0);
  }
}

#endif //TERRAINREDISTANCEFIXTURES_H
