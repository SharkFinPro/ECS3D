#include "CollisionSystem.h"
#include "PhysicsSystem.h"
#include "PhysicsTestHelpers.h"
#include "TestScene.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/HingeJoint.h"
#include "objects/components/RigidBody.h"
#include "objects/components/RotationConvention.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/BoxCollider.h"
#include "objects/components/collisions/CapsuleCollider.h"
#include "objects/components/collisions/CylinderCollider.h"
#include <glm/glm.hpp>
#include <glm/trigonometric.hpp>
#include <gtest/gtest.h>
#include <algorithm>
#include <cmath>
#include <memory>
#include <uuid.h>

// The overlap push turns a body, and its spin has to turn with it. These are thin bodies spinning about their length,
// where a spin left behind turns into a tumble that costs hundreds of times the energy.
namespace {
  constexpr float tick = 1.0f / 50.0f;
  constexpr float length = 2.0f;
  constexpr float spinSpeed = 500.0f; // radians per second

  struct Rod {
    fixtures::Scene scene = fixtures::makeScene();
    CollisionSystem collisions;
    std::shared_ptr<Object> object;
    std::shared_ptr<RigidBody> body;
    float radius = 0.0f;

    void add(const float thickness, const glm::vec3& position, const glm::vec3& turn, const bool gravity)
    {
      radius = thickness;
      object = fixtures::addObject(scene, "Rod", position);
      fixtures::transformOf(object)->setRotation(turn);
      body = physicsFixtures::addBody(object, gravity);
    }

    void step()
    {
      PhysicsSystem::fixedUpdate(*scene.objectManager, tick);
      collisions.fixedUpdate(*scene.objectManager, tick);
    }

    [[nodiscard]] glm::vec3 axis() const
    {
      return eulerDegreesToQuat(fixtures::transformOf(object)->getRotation()) * glm::vec3(0, 1, 0);
    }

    [[nodiscard]] glm::vec3 spin() const
    {
      return glm::radians(body->getAngularVelocity());
    }

    // Per unit mass, with a solid cylinder's inertia, which is within a few percent of the capsule's.
    [[nodiscard]] float kineticEnergy() const
    {
      const auto velocity = body->getVelocity() / tick;
      const float along = glm::dot(spin(), axis());
      const float across = std::max(glm::dot(spin(), spin()) - along * along, 0.0f);
      const float acrossInertia = (3.0f * radius * radius + length * length) / 12.0f;

      return 0.5f * (glm::dot(velocity, velocity) + 0.5f * radius * radius * along * along + acrossInertia * across);
    }
  };

  void addFloor(const fixtures::Scene& scene, const float tilt)
  {
    const auto floor = fixtures::addObject(scene, "Floor", { 0, -1, 0 }, { 2000, 1, 2000 });
    fixtures::transformOf(floor)->setRotation({ 0, 0, tilt });
    fixtures::addBoxCollider(floor);
  }

  [[nodiscard]] glm::vec3 normalOf(const float tilt)
  {
    return { -std::sin(glm::radians(tilt)), std::cos(glm::radians(tilt)), 0.0f };
  }

  // A capsule ten degrees off the floor's plane, its lower end 0.09 into the floor, so the push turns it.
  Rod sunkenRod(const float radius, const float lean, const float tilt)
  {
    Rod rod;
    addFloor(rod.scene, tilt);
    const float above = radius + (length / 2 - radius) * std::sin(glm::radians(10.0f)) - 0.09f;
    rod.add(radius, glm::vec3(0, -1, 0) + normalOf(tilt) * (1.0f + above), { 0, 0, lean }, false);
    fixtures::addCapsuleCollider(rod.object, radius, length);

    return rod;
  }
}

TEST(SeparationTurn, AThinRodPushedOutOfTheFloorKeepsItsSpinAboutItsLength)
{
  for (const float radius : { 0.02f, 0.05f, 0.1f, 0.2f })
  {
    Rod rod = sunkenRod(radius, 80.0f, 0.0f);
    const auto start = rod.axis();
    rod.body->setAngularVelocity(glm::degrees(start * spinSpeed));
    const float before = rod.kineticEnergy();

    rod.step();

    EXPECT_GT(glm::degrees(std::acos(glm::dot(start, rod.axis()))), 2.0f) << radius;
    EXPECT_LT(rod.kineticEnergy(), before * 1.001f) << radius;
    EXPECT_GT(glm::dot(glm::normalize(rod.spin()), rod.axis()), 0.99999f) << radius;
  }
}

// The turn goes about the center of mass, and the spin still turns with it.
TEST(SeparationTurn, AnOffCenterRodKeepsItsSpinAboutItsLength)
{
  Rod rod = sunkenRod(0.02f, 80.0f, 0.0f);
  rod.body->setCenterOfMass({ 0.0f, 0.3f, 0.0f });
  const auto start = rod.axis();
  rod.body->setAngularVelocity(glm::degrees(start * spinSpeed));

  rod.step();

  EXPECT_GT(glm::degrees(std::acos(glm::dot(start, rod.axis()))), 2.0f);
  EXPECT_GT(glm::dot(glm::normalize(rod.spin()), rod.axis()), 0.99999f);
  EXPECT_LT(glm::length(rod.spin()), spinSpeed * 1.001f);
}

// The push tips a level rod out of level, and the turned spin's vertical part is what the lock drops.
TEST(SeparationTurn, ARodWithALockedAxisGainsNoEnergyFromThePush)
{
  Rod rod = sunkenRod(0.02f, 90.0f, 10.0f);
  rod.body->setLockedRotation(axisLock::y);
  const auto start = rod.axis();
  rod.body->setAngularVelocity(glm::degrees(start * spinSpeed));
  const float before = rod.kineticEnergy();

  rod.step();

  EXPECT_GT(glm::degrees(std::acos(glm::dot(start, rod.axis()))), 2.0f);
  EXPECT_FLOAT_EQ(rod.body->getAngularVelocity().y, 0.0f);
  EXPECT_LT(rod.kineticEnergy(), before * 1.001f);
  EXPECT_GT(rod.kineticEnergy(), before * 0.9f);
}

TEST(SeparationTurn, AHingeCorrectionTurnsTheSpinWithTheBody)
{
  Rod rod;
  rod.add(0.02f, { 0, 10, 0 }, { 0, 0, 90 }, false);
  fixtures::addCapsuleCollider(rod.object, rod.radius, length);
  const auto joint = std::make_shared<HingeJoint>();
  rod.object->addComponent(joint);
  joint->setConnectedObject(uuids::uuid{});
  joint->setAnchor(glm::vec3(0));
  joint->setAxis({ 0, 1, 0 });
  rod.step();
  fixtures::transformOf(rod.object)->setRotation({ 0, 0, 85 });
  rod.body->setAngularVelocity(glm::degrees(rod.axis() * spinSpeed));
  const float before = rod.kineticEnergy();

  rod.step();

  EXPECT_LT(rod.axis().y, 0.05f);
  EXPECT_LT(rod.kineticEnergy(), before * 1.001f);
  EXPECT_GT(glm::dot(glm::normalize(rod.spin()), rod.axis()), 0.9999f);
}

// A thin cylinder dropped onto a slope, spun up by rolling and tumbling down it.
TEST(SeparationTurn, AThinCylinderDroppedOnASlopeNeverHasMoreEnergyThanItFellWith)
{
  constexpr float tilt = 35.26f;
  constexpr float radius = 0.02f;
  Rod rod;
  addFloor(rod.scene, tilt);
  rod.add(radius, glm::vec3(0, -1, 0) + normalOf(tilt) * (1.0f + radius + 2.001f),
          { 318.802f, 257.580f, 292.280f }, true);
  fixtures::addCylinderCollider(rod.object, radius, length);
  const float gravity = -rod.body->getGravity() * PhysicsSystem::unitsPerMeter;
  const auto height = [&rod] { return fixtures::transformOf(rod.object)->getPosition().y; };
  const float start = gravity * height();

  float gained = 0.0f;
  float fastest = 0.0f;
  for (int i = 0; i < 100; ++i)
  {
    rod.step();
    gained = std::max(gained, rod.kineticEnergy() + gravity * height() - start);
    fastest = std::max(fastest, glm::length(rod.spin()));
  }

  EXPECT_GT(fastest, 200.0f);
  // The integration's own drift is a few percent of the two units dropped.
  EXPECT_LT(gained, gravity * 0.5f);
}
