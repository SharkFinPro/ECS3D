#include "MeshSideContactFixtures.h"

#include <gtest/gtest.h>
#include <glm/vec3.hpp>
#include <algorithm>

namespace {
  using namespace meshSideContactFixtures;
  using namespace meshWorld;

  // A floor, and beside it a wall facing -z in z = 0 that stands out by height from x = 0 on.
  Geometry wallWithLip(const float height)
  {
    Geometry geometry;
    geometry.floor(-80, 600, -40, 5);
    geometry.quad({ -80, -1, 0 }, { 0, -1, 0 }, { 0, 6, 0 }, { -80, 6, 0 }, { 0, 0, -1 });
    geometry.solid({ 0, -1, -height }, { 600, 6, 2 });

    return geometry;
  }

  // The most a body slid into the lip rose over where it started.
  float riseOf(const Geometry& geometry, const Shape shape, const glm::vec3& at, const glm::vec3& velocity)
  {
    World world(geometry);
    const auto body = world.add(shape, at);
    body.body->setVelocity(velocity);

    float rise = 0.0f;
    for (int i = 0; i < 40; ++i)
    {
      world.step();
      rise = std::max(rise, body.position().y - at.y);
    }

    return rise;
  }
}

// Where in a tick a fast body arrives decides how it meets the lip, so the starts cover one tick's move. At the step,
// which stands as high as the body's middle, it can hop or be left leaning, so only a throw is ruled out there.
TEST(MeshSideContactLong, AFastCylinderIsNotThrownByALipOnAWallOrByAStep)
{
  for (int start = 0; start < 24; ++start)
  {
    const float x = -12.0f - static_cast<float>(start) / 12.0f;
    SCOPED_TRACE(testing::Message() << "from " << x);
    for (const float height : { 0.05f, 0.2f })
    {
      EXPECT_LT(riseOf(wallWithLip(height), Shape::cylinder, { x, 0.5f, -0.4995f }, { 2, 0, 0.01f }), 0.1f)
        << "lip " << height;
    }

    EXPECT_LT(riseOf(step(0.5f), Shape::cylinder, { x, 0.5f, 0.3f }, { 2, 0, 0 }), 1.0f) << "step";
  }
}
