#include <gtest/gtest.h>

#include "HingeJointFixtures.h"
#include "RigidBodyAxisLockFixtures.h"

#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>
#include <glm/vec3.hpp>
#include <uuid.h>
#include <algorithm>
#include <cstdint>

namespace {
  using fixtures::transformOf;
  using namespace hingeFixtures;
  using namespace axisLockFixtures;

  // A yaw-only panel at startYaw, spinning at 90 degrees a second on a vertical hinge at local x = hingeAt, with
  // the velocity that spin gives its center. connected nil hinges it to the world.
  Part spinningPanel(World& world, const float startYaw, const float hingeAt, const uuids::uuid& connected,
                     const std::uint8_t lockedRotation)
  {
    auto panel = world.box("Panel", { 0, 5, 0 }, { 1.0f, 1.0f, 0.1f }, 10.0f);
    panel.body->setDoGravity(false);
    panel.body->setAngularDamping(0.0f);
    panel.body->setLockedRotation(lockedRotation);
    transformOf(panel.object)->setRotation({ 0, startYaw, 0 });
    hinge(panel, connected, { hingeAt, 0, 0 }, { 0, 1, 0 });

    const glm::vec3 arm = panel.orientation() * glm::vec3(hingeAt, 0, 0);
    panel.body->setAngularVelocity({ 0, 90, 0 });
    panel.body->setVelocity(glm::cross(glm::vec3(0, glm::radians(90.0f), 0), -arm) * tick);

    return panel;
  }

  // The slowest and fastest yaw rates over six seconds, a turn and a half.
  struct SpinRange {
    float slowest = 90.0f;
    float fastest = 90.0f;
  };

  SpinRange spinPanel(const float startYaw, const float hingeAt, const bool toBody,
                      const std::uint8_t lockedRotation = tipping)
  {
    World world(false);
    uuids::uuid connected;
    if (toBody)
    {
      const auto post = world.box("Post", { 0, 1, 0 }, glm::vec3(0.2f), 10.0f);
      post.body->setLockedMovement(everyAxis);
      post.body->setLockedRotation(everyAxis);
      connected = post.object->getUUID();
    }
    const auto panel = spinningPanel(world, startYaw, hingeAt, connected, lockedRotation);

    SpinRange range;
    for (int i = 0; i < 6 * ticksPerSecond; ++i)
    {
      world.step();
      range.slowest = std::min(range.slowest, panel.body->getAngularVelocity().y);
      range.fastest = std::max(range.fastest, panel.body->getAngularVelocity().y);
    }

    return range;
  }
}

TEST(RigidBodyAxisLockLong, AHingedPanelLockedUprightKeepsSpinningFromAnyYaw)
{
  // About its own middle, and as a door about an edge, which the hinge's drift correction slows a little whether or
  // not it is locked.
  for (const float hingeAt : { 0.0f, -1.0f })
  {
    const auto unlocked = spinPanel(0.0f, hingeAt, false, 0);
    EXPECT_GT(unlocked.slowest, hingeAt == 0.0f ? 89.0f : 75.0f);
    for (const float yaw : { 0.0f, 45.0f, 89.0f, 135.0f, 180.0f, 270.0f })
    {
      for (const bool toBody : { false, true })
      {
        const auto range = spinPanel(yaw, hingeAt, toBody);
        EXPECT_NEAR(range.slowest, unlocked.slowest, 1.0f) << yaw << " " << toBody << " " << hingeAt;
        EXPECT_NEAR(range.fastest, unlocked.fastest, 1.0f) << yaw << " " << toBody << " " << hingeAt;
      }
    }
  }
}
