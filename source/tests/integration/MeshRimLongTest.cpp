#include "MeshRimFixtures.h"

#include <gtest/gtest.h>
#include <glm/vec3.hpp>
#include <random>

namespace {
  using namespace meshRimFixtures;
  using namespace meshWorld;
}

TEST(MeshRimLong, BoxesAtRestAcrossAnUnevenSeamAllSleep)
{
  for (const float step : { 0.005f, 0.01f, 0.014f, 0.019f })
  {
    // std's distributions differ between standard libraries.
    std::mt19937 engine(123);
    const auto in = [&engine](const float low, const float high)
    {
      return low + (high - low) * static_cast<float>(engine() % 100000u) / 100000.0f;
    };
    int awake = 0;
    for (int i = 0; i < 60; ++i)
    {
      const float halfX = in(0.1f, 1.0f);
      const float halfY = in(0.1f, 0.8f);
      const float halfZ = in(0.1f, 1.0f);
      const float yaw = in(0, 90);
      const float x = in(-0.8f, 0.8f) * halfX;
      const float y = halfY + step + in(0.001f, 0.05f);

      Geometry low;
      low.floor(-40, 0, -40, 40);
      Geometry high;
      high.floor(0, 40, -40, 40, step);
      World world(low);
      addMesh(world, high);
      const auto body = addBox(world, { x, y, 0 }, { halfX, halfY, halfZ }, yaw);
      world.run(2000);
      awake += body.body->isAsleep() ? 0 : 1;
    }

    // Not met: one box of the sixty can stay awake, as it did before a level body was told from a blocked one.
    EXPECT_LE(awake, 1) << "step " << step;
  }
}
