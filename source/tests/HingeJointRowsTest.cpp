#include <gtest/gtest.h>

#include "ContactSolver.h"
#include "PhysicsSystem.h"
#include "TestScene.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/HingeJoint.h"
#include "objects/components/RigidBody.h"
#include "objects/components/Transform.h"

#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/trigonometric.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <string>
#include <vector>

// The joint rows of ContactSolver::solve, driven directly: the hinges are handed over as world-space JointPairs and
// the bodies are stepped by PhysicsSystem, so nothing of CollisionSystem is involved.
namespace {
  using fixtures::addObject;
  using fixtures::transformOf;

  constexpr float tick = 1.0f / 50.0f;
  constexpr float maxGap = 0.01f;

  struct Part {
    std::shared_ptr<Object> object;
    std::shared_ptr<RigidBody> body;

    [[nodiscard]] glm::vec3 position() const
    {
      return transformOf(object)->getPosition();
    }

    [[nodiscard]] glm::quat orientation() const
    {
      return transformOf(object)->getOrientation();
    }

    [[nodiscard]] glm::vec3 point(const glm::vec3& local) const
    {
      return position() + orientation() * local;
    }

    [[nodiscard]] glm::vec3 direction(const glm::vec3& local) const
    {
      return orientation() * local;
    }
  };

  // A hinge between a part and another part (or the world when other is null), in each side's local frame. The
  // world side holds the point and axis it was given.
  struct Hinge {
    const Part* part = nullptr;
    const Part* other = nullptr;
    glm::vec3 anchor{ 0 };
    glm::vec3 axis{ 0, 0, 1 };
    glm::vec3 otherAnchor{ 0 };
    glm::vec3 otherAxis{ 0, 0, 1 };
    float bearingDamping = 0.0f;
    // The world side takes the pose the part has when the hinge is first solved, as the sim's binding does.
    bool bindOnFirstSolve = false;
    std::shared_ptr<HingeJoint> key = std::make_shared<HingeJoint>();
    glm::vec3 linearImpulse{ 0 };
    glm::vec3 angularImpulse{ 0 };

    [[nodiscard]] glm::vec3 worldAnchor() const
    {
      return part->point(anchor);
    }

    [[nodiscard]] glm::vec3 worldOtherAnchor() const
    {
      return other ? other->point(otherAnchor) : otherAnchor;
    }

    [[nodiscard]] float gap() const
    {
      return glm::length(worldAnchor() - worldOtherAnchor());
    }

    [[nodiscard]] float axisDegrees() const
    {
      const auto a = part->direction(axis);
      const auto b = other ? other->direction(otherAxis) : otherAxis;

      return glm::degrees(std::acos(std::clamp(glm::dot(a, b), -1.0f, 1.0f)));
    }

    [[nodiscard]] JointPair pair() const
    {
      JointPair result;
      result.joint = key.get();
      result.body = part->body.get();
      result.otherBody = other ? other->body.get() : nullptr;
      result.anchor = worldAnchor();
      result.otherAnchor = worldOtherAnchor();
      result.axis = part->direction(axis);
      result.otherAxis = other ? other->direction(otherAxis) : otherAxis;
      result.bearingDamping = bearingDamping;
      result.linearImpulse = linearImpulse;
      result.angularImpulse = angularImpulse;

      return result;
    }
  };

  struct Rig {
    fixtures::Scene scene = fixtures::makeScene();
    ContactSolver::Cache cache;

    Part box(const std::string& name, const glm::vec3& position, const glm::vec3& halfExtents, const float mass)
    {
      const auto object = addObject(scene, name, position, halfExtents);
      fixtures::addBoxCollider(object);
      auto body = fixtures::addRigidBody(object);
      body->setMass(mass);

      return { object, body };
    }

    // One tick as the server runs it: the bodies move and take gravity, then the island's hinges are solved.
    void step(std::vector<Hinge>& hinges)
    {
      PhysicsSystem::fixedUpdate(*scene.objectManager, tick);

      std::vector<JointPair> pairs;
      pairs.reserve(hinges.size());
      for (auto& hinge : hinges)
      {
        if (hinge.bindOnFirstSolve)
        {
          hinge.otherAnchor = hinge.worldAnchor();
          hinge.otherAxis = hinge.part->direction(hinge.axis);
          hinge.bindOnFirstSolve = false;
        }

        pairs.push_back(hinge.pair());
      }

      std::vector<ContactSolver::CachedContact> resolved;
      std::vector<JointImpulse> impulses;
      ContactSolver::solve({}, pairs, cache, resolved, impulses, tick);

      for (const auto& impulse : impulses)
      {
        for (auto& hinge : hinges)
        {
          if (hinge.key.get() == impulse.joint)
          {
            hinge.linearImpulse = impulse.linearImpulse;
            hinge.angularImpulse = impulse.angularImpulse;
          }
        }
      }

      recordSweeps();
    }

    // As CollisionSystem does after its solve, so the next step takes each move as one the solve has seen.
    void recordSweeps() const
    {
      for (const auto& object : scene.objectManager->getAllObjects())
      {
        if (const auto body = object->getComponent<RigidBody>(ComponentType::rigidBody))
        {
          body->setLastSweep({ body->getVelocity(), transformOf(object)->getPosition() });
        }
      }
    }

    void run(std::vector<Hinge>& hinges, const int ticks)
    {
      for (int i = 0; i < ticks; ++i)
      {
        step(hinges);
      }
    }
  };

  bool isFinite(const glm::vec3& v)
  {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
  }
}

TEST(HingeJointRows, APendulumHingedToTheWorldSwingsAndKeepsItsAnchorAndAxis)
{
  Rig rig;
  const glm::vec3 pivot(0, 10, 0);
  const auto beam = rig.box("Beam", pivot + glm::vec3(2, 0, 0), { 2.0f, 0.2f, 0.2f }, 10.0f);
  std::vector<Hinge> hinges(1);
  hinges[0].part = &beam;
  hinges[0].anchor = { -2, 0, 0 };
  hinges[0].otherAnchor = pivot;

  float worstGap = 0.0f;
  float worstAxis = 0.0f;
  float lowest = pivot.y;
  for (int i = 0; i < 250; ++i)
  {
    rig.step(hinges);
    worstGap = std::max(worstGap, hinges[0].gap());
    worstAxis = std::max(worstAxis, hinges[0].axisDegrees());
    lowest = std::min(lowest, beam.position().y);
  }

  EXPECT_LT(worstGap, maxGap);
  EXPECT_LT(worstAxis, 1.0f);
  EXPECT_LT(lowest, pivot.y - 1.0f);
}

TEST(HingeJointRows, ABodyHingedAboutZKeepsItsSpinAboutZAndLosesItAboutX)
{
  Rig rig;
  const auto body = rig.box("Body", { 0, 10, 0 }, glm::vec3(1), 10.0f);
  body.body->setDoGravity(false);
  std::vector<Hinge> hinges(1);
  hinges[0].part = &body;
  hinges[0].bindOnFirstSolve = true;
  body.body->setAngularVelocity({ 60, 0, 90 });

  rig.step(hinges);

  const auto spin = body.body->getAngularVelocity();
  const float along = glm::dot(spin, body.direction({ 0, 0, 1 }));
  const float across = glm::length(spin - body.direction({ 0, 0, 1 }) * along);
  EXPECT_NEAR(along, 90.0f * std::exp(-body.body->getAngularDamping() * PhysicsSystem::referenceStep), 0.5f);
  EXPECT_LT(across, 0.5f);
}

TEST(HingeJointRows, TheBearingBrakesTheSpinAboutTheAxis)
{
  Rig rig;
  const auto free = rig.box("Free", { -3, 10, 0 }, glm::vec3(1), 1.0f);
  const auto damped = rig.box("Damped", { 3, 10, 0 }, glm::vec3(1), 1.0f);
  std::vector<Hinge> hinges(2);
  hinges[0].part = &free;
  hinges[0].otherAnchor = { -3, 10, 0 };
  hinges[1].part = &damped;
  hinges[1].otherAnchor = { 3, 10, 0 };
  hinges[1].bearingDamping = 2.0f;
  for (const auto& part : { free, damped })
  {
    part.body->setDoGravity(false);
    part.body->setAngularVelocity({ 0, 0, 360 });
  }

  rig.run(hinges, 50);

  const float freeSpin = free.body->getAngularVelocity().z;
  const float dampedSpin = damped.body->getAngularVelocity().z;
  const float engine = std::exp(-free.body->getAngularDamping() * 50.0f * PhysicsSystem::referenceStep);
  const float expected = std::pow(1.0f - 2.0f * tick, 50.0f);
  EXPECT_NEAR(freeSpin, 360.0f * engine, 360.0f * engine * 0.01f);
  EXPECT_NEAR(dampedSpin / freeSpin, expected, expected * 0.05f);
}

TEST(HingeJointRows, AnAxisKnockedOutOfLineIsTurnedBackByThePushesNotTheVelocity)
{
  Rig rig;
  const auto body = rig.box("Body", { 0, 10, 0 }, glm::vec3(1), 10.0f);
  body.body->setDoGravity(false);
  std::vector<Hinge> hinges(1);
  hinges[0].part = &body;
  hinges[0].otherAnchor = { 0, 10, 0 };
  rig.run(hinges, 3);

  transformOf(body.object)->setRotation({ 10, 0, 0 });
  const float knocked = hinges[0].axisDegrees();

  rig.step(hinges);
  const float afterOne = hinges[0].axisDegrees();
  const float spin = glm::length(body.body->getAngularVelocity());
  rig.run(hinges, 9);

  EXPECT_NEAR(knocked, 10.0f, 0.01f);
  EXPECT_LT(afterOne, knocked * 0.5f);
  EXPECT_LT(hinges[0].axisDegrees(), 0.1f);
  EXPECT_LT(spin, 0.1f);
}

TEST(HingeJointRows, TwoBodiesHingedToEachOtherAreHeldTogether)
{
  Rig rig;
  const auto anchored = rig.box("Anchored", { 0, 10, 0 }, glm::vec3(1), 10.0f);
  const auto swinging = rig.box("Swinging", { 3, 10, 0 }, { 2.0f, 0.2f, 0.2f }, 10.0f);
  anchored.body->setDoGravity(false);
  std::vector<Hinge> hinges(1);
  hinges[0].part = &swinging;
  hinges[0].other = &anchored;
  hinges[0].anchor = { -3, 0, 0 };

  float worst = 0.0f;
  float worstAxis = 0.0f;
  for (int i = 0; i < 100; ++i)
  {
    rig.step(hinges);
    worst = std::max(worst, hinges[0].gap());
    worstAxis = std::max(worstAxis, hinges[0].axisDegrees());
  }

  EXPECT_LT(worst, maxGap);
  EXPECT_LT(worstAxis, 1.0f);
  EXPECT_LT(anchored.position().y, 10.0f - 1.0f);
  EXPECT_LT(swinging.position().y, 10.0f - 1.0f);
}

TEST(HingeJointRows, ABodyHungFromItsHingeIsHeldUpAndAPairInFreeFallIsNot)
{
  Rig rig;
  const auto hung = rig.box("Hung", { 0, 8, 0 }, { 0.2f, 2.0f, 0.2f }, 10.0f);
  const auto first = rig.box("First", { 10, 20, 0 }, glm::vec3(1), 10.0f);
  const auto second = rig.box("Second", { 14, 20, 0 }, glm::vec3(1), 10.0f);
  std::vector<Hinge> hinges(2);
  hinges[0].part = &hung;
  hinges[0].anchor = { 0, 2, 0 };
  hinges[0].otherAnchor = { 0, 10, 0 };
  hinges[1].part = &second;
  hinges[1].other = &first;
  hinges[1].anchor = { -2, 0, 0 };
  hinges[1].otherAnchor = { 2, 0, 0 };
  hinges[1].axis = { 0, 0, 1 };

  // The pair turns about the point between them, so the hinge pulls each toward it and, as they go over, upward.
  const float spin = glm::radians(90.0f);
  first.body->setVelocity({ 0, -2.0f * spin * tick, 0 });
  second.body->setVelocity({ 0, 2.0f * spin * tick, 0 });
  first.body->setAngularVelocity({ 0, 0, 90 });
  second.body->setAngularVelocity({ 0, 0, 90 });

  bool fallingStayedTrue = true;
  for (int i = 0; i < 100; ++i)
  {
    rig.step(hinges);
    fallingStayedTrue = fallingStayedTrue && first.body->isFalling() && second.body->isFalling();
  }

  EXPECT_FALSE(hung.body->isFalling());
  EXPECT_TRUE(fallingStayedTrue);
}

TEST(HingeJointRows, AJointWithAnAnchorThatIsNotFiniteLeavesTheRestOfTheIslandAlone)
{
  constexpr float huge = 3.0e38f;
  constexpr float nan = std::numeric_limits<float>::quiet_NaN();

  // The second hinge's two anchors are not finite, or are finite but further apart than a float can hold.
  for (const bool overflow : { false, true })
  {
    Rig rig;
    const auto held = rig.box("Held", { 0, 10, 0 }, glm::vec3(1), 10.0f);
    const auto other = rig.box("Other", { 4, 10, 0 }, glm::vec3(1), 10.0f);
    held.body->setDoGravity(false);
    other.body->setDoGravity(false);
    held.body->setVelocity({ 0.1f, 0, 0 });

    std::vector<Hinge> hinges(2);
    hinges[0].part = &held;
    hinges[0].otherAnchor = { 0, 10, 0 };
    hinges[1].part = &other;
    hinges[1].other = &held;
    if (overflow)
    {
      transformOf(other.object)->setPosition({ -huge, 10, 0 });
      hinges[1].otherAnchor = { huge, 0, 0 };
    }
    else
    {
      hinges[1].anchor = { nan, 0, 0 };
    }

    rig.step(hinges);

    EXPECT_TRUE(isFinite(held.position()));
    EXPECT_TRUE(isFinite(held.body->getVelocity()));
    EXPECT_TRUE(isFinite(held.body->getAngularVelocity()));
    // The hinge to the world still holds it, so the broken one took nothing else down with it.
    EXPECT_NEAR(held.body->getVelocity().x, 0.0f, 0.01f);
    EXPECT_NEAR(held.position().y, 10.0f, 0.01f);
  }
}

TEST(HingeJointRows, ARodHingedFarFromItsCenterHoldsItsAnchor)
{
  Rig rig;
  const glm::vec3 reach(76.8f, 89.6f, 38.4f);
  const auto rod = rig.box("Rod", { 0, 10, 0 }, { 0.5f, 0.05f, 0.05f }, 10.0f);
  std::vector<Hinge> hinges(1);
  hinges[0].part = &rod;
  hinges[0].anchor = reach;
  hinges[0].otherAnchor = rod.position() + reach;

  float worstGap = 0.0f;
  float lowest = rod.position().y;
  for (int i = 0; i < 50; ++i)
  {
    rig.step(hinges);
    worstGap = std::max(worstGap, hinges[0].gap());
    lowest = std::min(lowest, rod.position().y);
  }

  // The point matrix here has an eigenvalue ratio near 1e7. The gap the passes leave depends on how the rotation
  // converges, which differs between compilers, so the bound only separates a held anchor from a blown-up or dropped
  // one: a rod that ignored its hinge would be several meters off by now.
  EXPECT_TRUE(std::isfinite(worstGap));
  EXPECT_LT(worstGap, 1.5f);
  EXPECT_LT(lowest, 10.0f - 0.2f);
}

TEST(HingeJointRows, ABodyThatDoesNotDoGravityIsNeverMarkedSupportedByItsHinge)
{
  Rig rig;
  const auto weightless = rig.box("Weightless", { 0, 8, 0 }, glm::vec3(1), 10.0f);
  const auto heavy = rig.box("Heavy", { 20, 8, 0 }, glm::vec3(1), 10.0f);
  weightless.body->setDoGravity(false);
  std::vector<Hinge> hinges(2);
  for (size_t i = 0; i < hinges.size(); ++i)
  {
    const auto& part = i == 0 ? weightless : heavy;
    hinges[i].part = &part;
    hinges[i].anchor = { 0, 2, 0 };
    hinges[i].otherAnchor = { part.position().x, 10, 0 };
  }

  // Swinging through the bottom of its arc, the weightless body is pulled up by the hinge as the heavy one is.
  weightless.body->setVelocity({ 0.5f, 0, 0 });
  heavy.body->setVelocity({ 0.5f, 0, 0 });

  bool weightlessStayedFalling = true;
  bool heavyWasHeld = false;
  for (int i = 0; i < 20; ++i)
  {
    rig.step(hinges);
    weightlessStayedFalling = weightlessStayedFalling && weightless.body->isFalling();
    heavyWasHeld = heavyWasHeld || !heavy.body->isFalling();
  }

  EXPECT_TRUE(heavyWasHeld);
  EXPECT_TRUE(weightlessStayedFalling);
}
