#include "MeshWorld.h"
#include "collisions/MeshContact.h"

#include <gtest/gtest.h>
#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <tuple>

// A cylinder's or capsule's side meets a lip's edge or face along a stretch, and is held along all of it. One point at
// an end of the stretch turns a fast body about it, which throws it.
namespace {
  using namespace meshWorld;

  // How low and how high the contacts that push the way of direction reach.
  struct Span {
    float low = 1e9f;
    float high = -1e9f;
  };

  Span spanOf(World& world, const Body& body, const glm::vec3& sweep, const glm::vec3& direction)
  {
    Span span;
    for (const auto& contact : collisions::findMeshContacts(*body.collider, *world.mesh, sweep))
    {
      if (glm::dot(contact.normal(), direction) < 0.99f)
      {
        continue;
      }
      for (const auto& point : contact.contactPoints())
      {
        span.low = std::min(span.low, point.y);
        span.high = std::max(span.high, point.y);
      }
    }

    return span;
  }

  // A floor, and beside it a wall facing -z in z = 0 that stands out by height from x = 0 on.
  Geometry wallWithLip(const float height)
  {
    Geometry geometry;
    geometry.floor(-80, 600, -40, 5);
    geometry.quad({ -80, -1, 0 }, { 0, -1, 0 }, { 0, 6, 0 }, { -80, 6, 0 }, { 0, 0, -1 });
    geometry.solid({ 0, -1, -height }, { 600, 6, 2 });

    return geometry;
  }

  // A floor up to x = 0, and a step of the height from there on.
  Geometry step(const float height)
  {
    Geometry geometry;
    geometry.floor(-80, 0, -40, 40);
    geometry.solid({ 0, -1, -40 }, { 600, height, 40 });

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

TEST(MeshSideContact, AnUprightSideAgainstAnUprightEdgeIsHeldFromEndToEnd)
{
  Geometry lip;
  lip.quad({ 0, -1, -0.2f }, { 5, -1, -0.2f }, { 5, 5, -0.2f }, { 0, 5, -0.2f }, { 0, 0, -1 });
  lip.quad({ 0, -1, -0.2f }, { 0, -1, 2 }, { 0, 5, 2 }, { 0, 5, -0.2f }, { -1, 0, 0 });
  const glm::vec3 away(-0.6f, 0, -0.8f);

  for (const float gap : { -0.005f, 0.002f, 0.02f })
  {
    for (const auto& [shape, middle, half] : { std::tuple{ Shape::cylinder, 0.5f, 0.5f },
                                               std::tuple{ Shape::capsule, 1.0f, 0.5f } })
    {
      SCOPED_TRACE(testing::Message() << nameOf(shape) << " apart " << gap);
      World world(lip);
      const auto body = world.add(shape, glm::vec3(0, middle, -0.2f) + away * (0.5f + gap));

      const auto span = spanOf(world, body, away * -0.03f, away);

      EXPECT_NEAR(span.low, middle - half, 0.01f);
      EXPECT_NEAR(span.high, middle + half, 0.01f);
    }
  }
}

TEST(MeshSideContact, ACylindersSideAgainstALowRiserIsHeldFromTheFloorToItsTop)
{
  for (const float tilt : { -1.0f, 0.0f, 1.0f })
  {
    for (const float x : { -0.511f, -0.501f, -0.496f })
    {
      SCOPED_TRACE(testing::Message() << "tilt " << tilt << " at " << x);
      World world(step(0.5f));
      const auto body = world.add(Shape::cylinder, { x, 0.5f, 0.3f }, { 0, 0, tilt });

      const auto span = spanOf(world, body, { 0.03f, 0, 0 }, { -1, 0, 0 });

      EXPECT_NEAR(span.low, 0.0f, 0.02f);
      EXPECT_NEAR(span.high, 0.5f, 0.02f);
    }
  }
}

// Where in a tick a fast body arrives decides how it meets the lip, so the starts cover one tick's move. At the step,
// which stands as high as the body's middle, it can hop or be left leaning, so only a throw is ruled out there.
TEST(MeshSideContact, AFastCylinderIsNotThrownByALipOnAWallOrByAStep)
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
