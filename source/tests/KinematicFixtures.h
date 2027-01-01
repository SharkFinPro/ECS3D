#ifndef KINEMATICFIXTURES_H
#define KINEMATICFIXTURES_H

#include "HingeJointFixtures.h"

#include <glm/vec3.hpp>
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

// A kinematic platform and what rides on it, for the RigidBodyKinematic suites.
namespace kinematicFixtures {
  using namespace hingeFixtures;

  // The platform's top is at y = 0.5.
  inline Part platformIn(World& world, const glm::vec3& halfExtents = { 6, 0.5f, 6 },
                         const glm::vec3& position = { 0, 0, 0 })
  {
    auto part = world.box("Platform", position, halfExtents, 10.0f);
    part.body->setKinematic(true);

    return part;
  }

  // In units a second, as a script or file leaves it in the body.
  inline void drive(const Part& part, const glm::vec3& unitsPerSecond)
  {
    part.body->setVelocity(unitsPerSecond * tick);
  }

  inline Part cube(World& world, const std::string& name, const glm::vec3& position)
  {
    return world.box(name, position, glm::vec3(0.5f), 2.0f);
  }

  // A box, a ball and a stack of three standing on the platform.
  inline std::vector<Part> ridersOn(World& world)
  {
    return { cube(world, "Box", { -3, 1.0f, 0 }), world.wheel("Ball", { 0, 1.0f, 0 }, 2.0f),
             cube(world, "Low", { 3, 1.0f, 0 }), cube(world, "Middle", { 3, 2.0f, 0 }),
             cube(world, "High", { 3, 3.0f, 0 }) };
  }

  inline std::vector<float> heightsAbove(const Part& platform, const std::vector<Part>& riders)
  {
    std::vector<float> heights;
    for (const auto& rider : riders)
    {
      heights.push_back(rider.position().y - platform.position().y);
    }

    return heights;
  }

  // The most any rider's height over the platform differs from before, over the ticks.
  inline float worstHeightChange(World& world, const Part& platform, const std::vector<Part>& riders,
                                 const std::vector<float>& before, const int ticks)
  {
    float worst = 0.0f;
    for (int i = 0; i < ticks; ++i)
    {
      world.step();
      const auto now = heightsAbove(platform, riders);
      for (size_t r = 0; r < now.size(); ++r)
      {
        worst = std::max(worst, std::fabs(now[r] - before[r]));
      }
    }

    return worst;
  }

  struct Elevator {
    World world{ false };
    Part platform = platformIn(world);
    std::vector<Part> riders = ridersOn(world);

    Elevator()
    {
      world.run(50);
    }
  };
}

#endif
