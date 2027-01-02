#include <gtest/gtest.h>

#include "TerrainRedistanceFixtures.h"
#include "terrain/TerrainBrush.h"
#include "terrain/TerrainGenerators.h"

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <tuple>
#include <vector>

namespace {
  using namespace terrainRedistanceFixtures;

  const glm::vec3 sphereCenter(30.3f, 30.2f, 30.1f);

  constexpr float sphereRadius = 12.0f;

  terrain::TerrainVolume sphereGround()
  {
    terrain::TerrainVolume volume(voxel);
    const terrain::SampleBox fillBox{ { 0, 0, 0 }, { 60, 60, 60 } };
    terrain::commit(volume, terrain::editSamples(volume, fillBox,
                                                 [](const glm::ivec3 sample, int16_t& distance, uint8_t& material)
    {
      distance = terrain::encodeDistance(glm::length(glm::vec3(sample) - sphereCenter) - sphereRadius);
      material = 1;
    }));
    return volume;
  }

  // The Godunov upwind update, written out independently of TerrainOps.
  float referenceUpwind(float a, float b, float c)
  {
    float sorted[] = { a, b, c };
    std::sort(std::begin(sorted), std::end(sorted));
    a = sorted[0];
    b = sorted[1];
    c = sorted[2];

    float u = a + 1.0f;

    if (u > b)
    {
      u = 0.5f * (a + b + std::sqrt(std::max(0.0f, 2.0f - (a - b) * (a - b))));

      if (u > c)
      {
        const float sum = a + b + c;
        const float squares = a * a + b * b + c * c;
        u = (sum + std::sqrt(std::max(0.0f, sum * sum - 3.0f * (squares - 1.0f)))) / 3.0f;
      }
    }

    return u;
  }

  // Flat ground with a steep dig and a blob, whose distances are no longer distance-like.
  terrain::TerrainVolume dugGround()
  {
    terrain::TerrainVolume volume(1.0f);
    terrain::commit(volume, terrain::fillFlat(volume, { 96, 96 }, 20.0f, 20.0f, 1));

    const std::tuple<terrain::BrushOp::Kind, glm::vec3, float> shapes[] = {
      { terrain::BrushOp::Kind::subtract, glm::vec3(40.0f, 20.0f, 40.0f), 12.0f },
      { terrain::BrushOp::Kind::add, glm::vec3(60.0f, 24.0f, 50.0f), 8.0f }
    };

    for (const auto& [kind, center, radius] : shapes)
    {
      terrain::BrushOp op;
      op.kind = kind;
      op.center = center;
      op.radius = radius;
      op.strength = 1.0f;
      op.falloff = 0.0f;
      op.material = 1;
      terrain::commit(volume, terrain::applyBrush(volume, op));
    }

    return volume;
  }

  // A plain redistance of box: 27-neighbor freeze, then full-grid Jacobi passes to convergence with no skipping.
  class ReferenceRedistance
  {
  public:
    ReferenceRedistance(const terrain::TerrainVolume& volume, const terrain::SampleBox& box)
      : m_min(box.min - glm::ivec3(1)), m_size(box.max - box.min + glm::ivec3(2)),
        m_encoded(count()), m_field(count()), m_fixed(count(), 0)
    {
      forEach([&](const glm::ivec3 local)
      {
        m_encoded[at(local)] = volume.distanceAtSample(m_min + local);
        m_field[at(local)] = terrain::decodeDistance(m_encoded[at(local)]);
      });

      forEach([&](const glm::ivec3 local) { freeze(local); });

      while (pass())
      {
      }
    }

    [[nodiscard]] size_t samples() const
    {
      return count();
    }

    // The encoded distance redistance should leave at sample.
    [[nodiscard]] int expectedAt(const glm::ivec3 sample) const
    {
      const size_t index = at(sample - m_min);
      return m_fixed[index] != 0 ? m_encoded[index] : terrain::encodeDistance(m_field[index]);
    }

  private:
    glm::ivec3 m_min;
    glm::ivec3 m_size;
    std::vector<int16_t> m_encoded;
    std::vector<float> m_field;
    std::vector<uint8_t> m_fixed;

    [[nodiscard]] size_t count() const
    {
      return static_cast<size_t>(m_size.x) * static_cast<size_t>(m_size.y) * static_cast<size_t>(m_size.z);
    }

    [[nodiscard]] size_t at(const glm::ivec3 local) const
    {
      return static_cast<size_t>(local.x + m_size.x * (local.y + m_size.y * local.z));
    }

    [[nodiscard]] bool onBorder(const glm::ivec3 local) const
    {
      return local.x == 0 || local.y == 0 || local.z == 0 || local.x == m_size.x - 1 || local.y == m_size.y - 1 ||
             local.z == m_size.z - 1;
    }

    template <typename Visit>
    void forEach(const Visit& visit) const
    {
      for (int z = 0; z < m_size.z; ++z)
      {
        for (int y = 0; y < m_size.y; ++y)
        {
          for (int x = 0; x < m_size.x; ++x)
          {
            visit(glm::ivec3(x, y, z));
          }
        }
      }
    }

    [[nodiscard]] bool signChangesAround(const glm::ivec3 local) const
    {
      const bool inside = m_encoded[at(local)] < 0;

      for (int dz = -1; dz <= 1; ++dz)
      {
        for (int dy = -1; dy <= 1; ++dy)
        {
          for (int dx = -1; dx <= 1; ++dx)
          {
            if ((m_encoded[at(local + glm::ivec3(dx, dy, dz))] < 0) != inside)
            {
              return true;
            }
          }
        }
      }

      return false;
    }

    void freeze(const glm::ivec3 local)
    {
      const size_t index = at(local);
      const bool frozen = onBorder(local) || m_encoded[index] == 0 || signChangesAround(local);

      m_fixed[index] = frozen ? 1 : 0;

      if (!frozen)
      {
        m_field[index] = m_encoded[index] < 0 ? -terrain::bandVoxels : terrain::bandVoxels;
      }
    }

    [[nodiscard]] float nearest(const glm::ivec3 local, const glm::ivec3 step) const
    {
      return std::min(std::abs(m_field[at(local - step)]), std::abs(m_field[at(local + step)]));
    }

    // One Jacobi pass; whether any sample changed.
    bool pass()
    {
      std::vector<float> next = m_field;
      bool changed = false;

      forEach([&](const glm::ivec3 local)
      {
        const size_t index = at(local);

        if (onBorder(local) || m_fixed[index] != 0)
        {
          return;
        }

        const float current = m_field[index];
        const float upwind = referenceUpwind(nearest(local, { 1, 0, 0 }), nearest(local, { 0, 1, 0 }),
                                             nearest(local, { 0, 0, 1 }));
        const float magnitude = std::min(std::abs(current), upwind);
        next[index] = std::signbit(current) ? -magnitude : magnitude;
        changed = changed || next[index] != current;
      });

      m_field.swap(next);
      return changed;
    }
  };

  // The largest difference, in encoded units, between the volume and the reference over box.
  int worstDifference(const terrain::TerrainVolume& volume, const ReferenceRedistance& reference,
                      const terrain::SampleBox& box)
  {
    int worst = 0;

    for (int z = box.min.z; z < box.max.z; ++z)
    {
      for (int y = box.min.y; y < box.max.y; ++y)
      {
        for (int x = box.min.x; x < box.max.x; ++x)
        {
          const glm::ivec3 sample(x, y, z);
          worst = std::max(worst, std::abs(volume.distanceAtSample(sample) - reference.expectedAt(sample)));
        }
      }
    }

    return worst;
  }
}

TEST(TerrainRedistanceLongTest, SphereKeepsItsSurfaceAndRegainsUnitSlope)
{
  auto volume = sphereGround();
  const terrain::SampleBox box{ { 5, 5, 5 }, { 55, 55, 55 } };
  flatten(volume, box);
  const terrain::TerrainVolume flattened = volume;

  const auto edits = terrain::redistance(volume, box);
  ASSERT_FALSE(edits.empty());
  terrain::commit(volume, edits);

  // Off-axis rays see the first-order Godunov error beside the frozen 0.4-scaled samples, up to about 0.18.
  const glm::vec3 directions[] = { { 1, 0, 0 },  { 0, 1, 0 },  { 1, 1, 0 },   { 1, 1, 1 },
                                   { 1, -2, 3 }, { -2, -1, 1 }, { -1, -3, -2 } };

  for (const glm::vec3 raw : directions)
  {
    const glm::vec3 direction = glm::normalize(raw);
    SCOPED_TRACE(::testing::Message() << direction.x << "," << direction.y << "," << direction.z);
    expectRayKeepsSurfaceAndSlope(flattened, volume, sphereCenter + direction * (sphereRadius + 3.0f), -direction,
                                  sphereRadius + 3.0f, 0.2f);
  }

  expectFrozenAndOutsideUnchanged(flattened, volume, box);
}

// On a grid large enough for the parallel passes, redistance must agree everywhere in the box with a plain reference.
TEST(TerrainRedistanceLongTest, MatchesAFullJacobiReferenceOnALargeBox)
{
  const terrain::TerrainVolume volume = dugGround();
  const terrain::SampleBox box{ { 4, 0, 4 }, { 84, 44, 84 } };
  const ReferenceRedistance reference(volume, box);
  ASSERT_GT(reference.samples(), 65536u);

  terrain::TerrainVolume redistanced(1.0f);
  redistanced.restoreChunks(volume.snapshotChunks());
  const auto edits = terrain::redistance(volume, box);
  ASSERT_FALSE(edits.empty());
  terrain::commit(redistanced, edits);

  // A unit or two of the encoding allows for floating-point contraction differing between this file and TerrainOps.
  EXPECT_LE(worstDifference(redistanced, reference, box), 2);
}
