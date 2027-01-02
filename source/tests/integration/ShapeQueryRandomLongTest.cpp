#include <gtest/gtest.h>

#include "ShapeQueryRandomFixtures.h"
#include "ShapeQueryTestHelpers.h"
#include "terrain/TerrainSampling.h"

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <cmath>
#include <random>

namespace {
  using fixtures::makeScene;
  using fixtures::Scene;
  using shapeQueryRandomFixtures::Random;
  using namespace shapeFixtures;

  // Whether any of many points over the sphere is in the ground. overlapSphere can miss that for a sphere wider than
  // the field's band.
  bool surfaceInGround(const Ground& ground, const glm::vec3& center, const float radius)
  {
    terrain::Sampler sampler(*ground.volume);
    const glm::quat inverse = glm::inverse(fixtures::transformOf(ground.object)->getOrientation());
    const float spacing = 0.4f * ground.volume->voxelSize();
    const int count = static_cast<int>(12.6f * (radius / spacing) * (radius / spacing));
    for (int i = 0; i < count; ++i)
    {
      const float y = 1.0f - 2.0f * (static_cast<float>(i) + 0.5f) / static_cast<float>(count);
      const float out = std::sqrt(1.0f - y * y);
      const float angle = 2.39996f * static_cast<float>(i);
      const glm::vec3 offset = radius * glm::vec3(out * std::cos(angle), y, out * std::sin(angle));
      if (sampler.distance(inverse * (center + offset)) < 0.0f)
      {
        return true;
      }
    }

    return false;
  }

  float hostileHeight(const int kind, const int x, const int z)
  {
    switch (kind)
    {
      case 0:
        return x == 24 ? 14.0f : 2.0f;
      case 1:
        return x + z == 48 ? 14.0f : 2.0f;
      case 2:
        return x == 24 && z == 24 ? 14.0f : 2.0f;
      default:
        return x > 24 ? 14.0f : 2.0f;
    }
  }

  // One of four shapes, the last a sphere wide enough to be cast by points on its surface, and the way it goes.
  struct HostileCast {
    QueryShape shape;
    glm::vec3 direction;
    bool wide;
  };

  HostileCast hostileCast(Random& random, const glm::quat& orientation, const float voxel, const int i)
  {
    const glm::vec3 across = random.vector(20.0f, 28.0f) * voxel;
    const float height = random.between(2.5f, 12.0f) * voxel;
    const float heading = random.between(0.0f, 6.28f);
    const float fall = random.between(-1.0f, 0.3f);
    const bool slanted = i / 4 % 2 == 1;
    const glm::vec3 local = glm::normalize(glm::vec3(std::cos(heading), slanted ? fall : 0.0f, std::sin(heading)));
    const glm::vec3 start = orientation * (glm::vec3(across.x, height, across.z) - local * 16.0f * voxel);
    const glm::vec3 turn = random.vector(0.0f, 360.0f);
    const QueryShape shapes[] = { sphereShape(start, 0.1f * voxel),
                                  boxShape(start, glm::vec3(2.0f, 0.3f, 1.0f) * voxel, turn),
                                  capsuleShape(start, 0.3f * voxel, 1.5f * voxel, turn),
                                  sphereShape(start, 5.0f * voxel) };

    return { shapes[i % 4], orientation * local, i % 4 == 3 };
  }

  // Counts the casts whose touch dense stepping can judge.
  void expectStopsWhereSteppingDoes(const Scene& scene, const Ground& ground, const HostileCast& query,
                                    const float voxel, int& checked)
  {
    const float step = 0.05f * voxel;
    auto moved = query.shape;
    const auto touches = [&](const float distance)
    {
      moved.center = query.shape.center + query.direction * distance;
      return (query.wide && surfaceInGround(ground, moved.center, moved.radius)) || !overlapping(scene, moved).empty();
    };

    float first = 0.0f;
    while (first < 30.0f * voxel && !touches(first))
    {
      first += step;
    }
    if (first == 0.0f || first >= 30.0f * voxel || !touches(first + 0.25f * voxel))
    {
      return;
    }

    const auto hit = cast(scene, query.shape, query.direction, 32.0f * voxel);
    ASSERT_TRUE(hit.has_value());
    EXPECT_LT(hit->distance, first + 0.25f * voxel);
    // A wide sphere is judged by points on its surface, which fall elsewhere than the test's.
    EXPECT_GT(hit->distance, first - (query.wide ? 0.6f * voxel : step));
    ++checked;
  }

  void expectHostileRound(Random& random, const float voxel, const int kind, int& checked)
  {
    const auto scene = makeScene();
    const auto ground = addHeightfield(scene, 48, voxel, [kind, voxel](const int x, const int z)
    {
      return hostileHeight(kind, x, z) * voxel;
    });

    // Every other round the terrain is turned about all three axes, and the casts with it.
    const glm::vec3 tilt = (kind + static_cast<int>(voxel)) % 2 ? glm::vec3(35, 20, 50) : glm::vec3(0);
    fixtures::transformOf(ground.object)->setRotation(tilt);
    const glm::quat orientation = fixtures::transformOf(ground.object)->getOrientation();

    for (int i = 0; i < 48; ++i)
    {
      SCOPED_TRACE(testing::Message() << voxel << " " << kind << " " << i);
      const auto query = hostileCast(random, orientation, voxel, i);
      expectStopsWhereSteppingDoes(scene, ground, query, voxel, checked);
      if (testing::Test::HasFatalFailure())
      {
        return;
      }
    }
  }
}

// Walls, a diagonal ridge, a spike and a cliff, which the field beside them does not show, on flat and tilted
// terrain. Grazes shallower than a cast's step are not asked about.
TEST(ShapeQueryRandomLongTest, ACastOverHostileTerrainStopsWhereDenseSteppingDoes)
{
  Random random{ std::mt19937(11u) };
  int checked = 0;

  for (const float voxel : { 0.5f, 1.0f, 2.5f })
  {
    for (int kind = 0; kind < 4; ++kind)
    {
      expectHostileRound(random, voxel, kind, checked);
      if (HasFatalFailure())
      {
        return;
      }
    }
  }

  EXPECT_GT(checked, 300);
}
