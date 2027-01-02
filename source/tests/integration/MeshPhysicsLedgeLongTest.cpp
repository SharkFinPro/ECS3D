#include <gtest/gtest.h>

#include "MeshPhysicsFixtures.h"

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace {
  using namespace meshPhysicsFixtures;
  using namespace meshWorld;
  using fixtures::transformOf;

  // A closed box mesh from low to high, facing out.
  void addBlock(Geometry& geometry, const glm::vec3& low, const glm::vec3& high)
  {
    const glm::vec3 a(low.x, high.y, low.z);
    const glm::vec3 b(low.x, high.y, high.z);
    const glm::vec3 c(high.x, high.y, high.z);
    const glm::vec3 d(high.x, high.y, low.z);
    const glm::vec3 e(low.x, low.y, low.z);
    const glm::vec3 f(low.x, low.y, high.z);
    const glm::vec3 g(high.x, low.y, high.z);
    const glm::vec3 h(high.x, low.y, low.z);
    geometry.quad(a, b, c, d);
    geometry.quad(e, h, g, f);
    geometry.quad(h, d, c, g);
    geometry.quad(e, f, b, a);
    geometry.quad(f, g, c, b);
    geometry.quad(e, a, d, h);
  }

  // Ground surfaces whose sides and steps a body's face reaches far behind.
  Geometry awkward(const std::string& kind)
  {
    Geometry geometry;
    if (kind == "trench")
    {
      geometry.quad({ -5, 0, -5 }, { -5, 0, 5 }, { -0.5f, 0, 5 }, { -0.5f, 0, -5 });
      geometry.quad({ -0.5f, 0, -5 }, { -0.5f, 0, 5 }, { -0.499f, -2, 5 }, { -0.499f, -2, -5 });
      geometry.quad({ -0.499f, -2, -5 }, { -0.499f, -2, 5 }, { 0.499f, -2, 5 }, { 0.499f, -2, -5 });
      geometry.quad({ 0.499f, -2, -5 }, { 0.499f, -2, 5 }, { 0.5f, 0, 5 }, { 0.5f, 0, -5 });
      geometry.quad({ 0.5f, 0, -5 }, { 0.5f, 0, 5 }, { 5, 0, 5 }, { 5, 0, -5 });
    }
    else if (kind == "pedestal")
    {
      addBlock(geometry, { -0.2f, -1, -0.2f }, { 0.2f, 0, 0.2f });
    }
    else if (kind == "stairs")
    {
      addBlock(geometry, { -3, -1, -2 }, { 0, 0, 2 });
      addBlock(geometry, { 0, -1.3f, -2 }, { 0.6f, -0.3f, 2 });
      addBlock(geometry, { 0.6f, -1.6f, -2 }, { 3, -0.6f, 2 });
    }
    else if (kind == "table")
    {
      addBlock(geometry, { -1, -0.05f, -1 }, { 1, 0, 1 });
    }
    else
    {
      addBlock(geometry, { -2, -0.02f, -0.05f }, { 2, 0, 0.05f });
    }

    return geometry;
  }

  struct Drop {
    Shape shape;
    glm::vec3 scale;
    glm::vec3 at;
    float turn;
  };

  struct Fall {
    float jump = 0.0f;   // the furthest a tick moved the body past its speed
    float gained = 0.0f; // the most its energy rose over what it started with
  };

  Fall fallOnto(const std::string& kind, const Drop& drop)
  {
    World world(awkward(kind));
    const auto body = world.add(drop.shape, drop.at);
    transformOf(body.object)->setScale(drop.scale);
    transformOf(body.object)->setRotation({ 0, 0, drop.turn });
    const float gravity = -body.body->getGravity() * PhysicsSystem::unitsPerMeter;
    const auto energy = [&body, gravity]
    {
      // A rigid body's velocity is its move over one tick.
      const glm::vec3 velocity = body.body->getVelocity() / tick;

      // The last term makes the sum exact in free fall, where a body moves before it speeds up.
      return 0.5f * glm::dot(velocity, velocity) + gravity * (body.position().y + 0.5f * velocity.y * tick);
    };

    const float start = energy();
    Fall fall;
    for (int step = 0; step < 2 * ticksPerSecond; ++step)
    {
      const glm::vec3 before = body.position();
      const float speed = glm::length(body.body->getVelocity());
      world.step();
      fall.jump = std::max(fall.jump, glm::distance(body.position(), before) - speed);
      fall.gained = std::max(fall.gained, energy() - start);
    }

    return fall;
  }
}

TEST(MeshPhysicsLong, BodiesOnTrenchesStairsAndLedgesNeitherJumpNorGainEnergy)
{
  // The first is a plank and the second a box, each sunk a little, then others falling across the edges.
  const std::vector<Drop> drops{
    { Shape::box, { 2, 0.05f, 0.5f }, { 0.1f, 0.045f, 0 }, 0 },
    { Shape::box, { 1, 0.05f, 0.5f }, { 0.3f, 0.045f, 0 }, 0 },
    { Shape::box, { 0.5f, 0.5f, 0.5f }, { 0.55f, 1.2f, 0.1f }, 17 },
    { Shape::sphere, { 1, 1, 1 }, { 0.45f, 1.0f, 0.0f }, 0 },
    { Shape::capsule, { 1, 1, 1 }, { 0.2f, 1.4f, 0.0f }, 80 },
    { Shape::cylinder, { 1, 1, 1 }, { 0.6f, 1.1f, 0.0f }, 35 },
    { Shape::hull, { 0.5f, 0.5f, 0.5f }, { -0.55f, 1.2f, 0.0f }, 25 },
  };

  for (const std::string kind : { "trench", "pedestal", "stairs", "table", "ledge" })
  {
    for (size_t i = 0; i < drops.size(); ++i)
    {
      const Fall fall = fallOnto(kind, drops[i]);
      EXPECT_LT(fall.jump, 0.06f) << kind << " " << i;
      EXPECT_LT(fall.gained, 1.0f) << kind << " " << i;
    }
  }
}
