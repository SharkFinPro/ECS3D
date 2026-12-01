#include <gtest/gtest.h>

#include "TestPrinters.h"
#include "TestScene.h"
#include "collisions/NarrowPhase.h"
#include "objects/Object.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/BoxCollider.h"
#include "objects/components/collisions/CapsuleCollider.h"
#include "objects/components/collisions/ConvexMeshCollider.h"
#include "objects/components/collisions/CylinderCollider.h"
#include "objects/components/collisions/SphereCollider.h"

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

namespace {
  using fixtures::addObject;
  using fixtures::expectNear;

  // GJK/EPA pairs converge rather than land exactly.
  constexpr float converged = 2e-2f;

  // A cylinder of radius 0.5 and height 1, upright unless turned.
  std::shared_ptr<CylinderCollider> cylinderAt(const fixtures::Scene& scene, const glm::vec3& position,
                                               const glm::vec3& rotation = glm::vec3(0))
  {
    const auto object = addObject(scene, "Cylinder", position);
    fixtures::transformOf(object)->setRotation(rotation);

    return fixtures::addCylinderCollider(object, 0.5f, 1.0f);
  }

  // The unit box [-1,1]^3 at the origin: its top face is y = 1.
  std::shared_ptr<BoxCollider> groundBox(const fixtures::Scene& scene)
  {
    return fixtures::addBoxCollider(addObject(scene, "Ground", { 0, 0, 0 }));
  }

  std::shared_ptr<ConvexMeshCollider> cubeHull(const fixtures::Scene& scene)
  {
    const auto object = addObject(scene, "Hull", { 0, 0, 0 });
    const auto collider = std::make_shared<ConvexMeshCollider>();
    object->addComponent(collider);

    return collider;
  }

  void moveTo(const Collider& collider, const glm::vec3& position)
  {
    collider.getOwner()->getComponent<Transform>(ComponentType::transform)->setPosition(position);
  }

  // The manifold points in an order that does not depend on which rim sample came first.
  std::vector<glm::vec3> sortedPoints(const collisions::Contact& contact)
  {
    const auto points = contact.contactPoints();
    std::vector<glm::vec3> sorted(points.begin(), points.end());
    std::ranges::sort(sorted, [](const glm::vec3& a, const glm::vec3& b) { return a.x * 10.0f + a.z < b.x * 10.0f + b.z; });

    return sorted;
  }

  void expectOnRim(const collisions::Contact& contact, const glm::vec3& axisPoint, const float height)
  {
    for (std::size_t i = 0; i < contact.pointCount; ++i)
    {
      const auto& point = contact.points[i];
      EXPECT_NEAR(point.y, height, converged) << "point " << i;
      EXPECT_NEAR(glm::length(glm::vec2(point.x - axisPoint.x, point.z - axisPoint.z)), 0.5f, converged)
        << "point " << i;
    }
  }
}

TEST(CylinderNarrowPhase, ACylinderStandingOnABoxTouchesAtFourRimPointsWhicheverOrder)
{
  const auto scene = fixtures::makeScene();
  const auto box = groundBox(scene);
  const auto cylinder = cylinderAt(scene, { 0, 1.45f, 0 });

  const auto cylinderFirst = collisions::findContact(*cylinder, *box);
  ASSERT_TRUE(cylinderFirst.has_value());
  EXPECT_NEAR(cylinderFirst->depth(), 0.05f, converged);
  EXPECT_GT(cylinderFirst->normal().y, 0.99f);
  ASSERT_EQ(cylinderFirst->pointCount, 4);
  expectOnRim(*cylinderFirst, { 0, 0, 0 }, 0.95f);
  for (std::size_t i = 0; i < cylinderFirst->pointCount; ++i)
  {
    EXPECT_NEAR(cylinderFirst->depthAt(i), 0.05f, converged);
  }

  const auto boxFirst = collisions::findContact(*box, *cylinder);
  ASSERT_TRUE(boxFirst.has_value());
  EXPECT_NEAR(boxFirst->depth(), 0.05f, converged);
  EXPECT_LT(boxFirst->normal().y, -0.99f);
  ASSERT_EQ(boxFirst->pointCount, 4);
  expectOnRim(*boxFirst, { 0, 0, 0 }, 0.95f);
}

TEST(CylinderNarrowPhase, ACylinderLyingOnABoxTouchesAtTheTwoEndsOfItsContactLine)
{
  const auto scene = fixtures::makeScene();
  const auto box = groundBox(scene);
  const auto cylinder = cylinderAt(scene, { 0, 1.45f, 0 }, { 0, 0, 90 });

  const auto contact = collisions::findContact(*cylinder, *box);
  ASSERT_TRUE(contact.has_value());
  EXPECT_NEAR(contact->depth(), 0.05f, converged);
  EXPECT_GT(contact->normal().y, 0.99f);
  ASSERT_EQ(contact->pointCount, 2);

  const auto points = sortedPoints(*contact);
  expectNear("left end", points[0], { -0.5f, 0.95f, 0 }, converged);
  expectNear("right end", points[1], { 0.5f, 0.95f, 0 }, converged);

  const auto boxFirst = collisions::findContact(*box, *cylinder);
  ASSERT_TRUE(boxFirst.has_value());
  EXPECT_LT(boxFirst->normal().y, -0.99f);
  EXPECT_EQ(boxFirst->pointCount, 2);
}

TEST(CylinderNarrowPhase, ACylinderTiltedOntoARimEdgeTouchesAtOnePoint)
{
  const auto scene = fixtures::makeScene();
  const auto box = groundBox(scene);
  // At 45 degrees the lowest point is 0.5 * cos + 0.5 * sin = 0.7071 below the center.
  const auto cylinder = cylinderAt(scene, { 0, 1.65f, 0 }, { 0, 0, 45 });

  const auto contact = collisions::findContact(*cylinder, *box);
  ASSERT_TRUE(contact.has_value());
  EXPECT_EQ(contact->pointCount, 0);
  EXPECT_GT(contact->normal().y, 0.99f);
  expectNear("point", contact->point, { 0, 1.65f - 0.7071f, 0 }, 3e-2f);
}

TEST(CylinderNarrowPhase, ACylinderAboveABoxDoesNotTouchUntilItIsLowered)
{
  const auto scene = fixtures::makeScene();
  const auto box = groundBox(scene);
  const auto cylinder = cylinderAt(scene, { 0, 1.7f, 0 });

  EXPECT_FALSE(collisions::findContact(*cylinder, *box).has_value());
  EXPECT_FALSE(collisions::intersects(*cylinder, *box));
  EXPECT_FALSE(collisions::intersects(*box, *cylinder));

  moveTo(*cylinder, { 0, 1.45f, 0 });
  EXPECT_TRUE(collisions::findContact(*cylinder, *box).has_value());
  EXPECT_TRUE(collisions::intersects(*cylinder, *box));
  EXPECT_TRUE(collisions::intersects(*box, *cylinder));
}

TEST(CylinderNarrowPhase, ACylinderOverhangingABoxHasEveryContactPointOnTheBoxFootprint)
{
  const auto scene = fixtures::makeScene();
  const auto box = groundBox(scene);
  const auto cylinder = cylinderAt(scene, { 1.2f, 1.45f, 0 });

  const auto contact = collisions::findContact(*cylinder, *box);
  ASSERT_TRUE(contact.has_value());
  ASSERT_GT(contact->pointCount, 1);

  bool clamped = false;
  for (std::size_t i = 0; i < contact->pointCount; ++i)
  {
    EXPECT_LE(contact->points[i].x, 1.0f + 1e-4f);
    clamped |= std::fabs(contact->points[i].x - 1.0f) < 1e-4f;
  }

  // Positive control: the rim does reach past the box's edge at x = 1.
  EXPECT_TRUE(clamped);
}

TEST(CylinderNarrowPhase, ASphereBesideTheSideIsPushedOutAlongTheRadius)
{
  const auto scene = fixtures::makeScene();
  const auto cylinder = cylinderAt(scene, { 0, 0, 0 });
  const auto sphere = fixtures::addSphereCollider(addObject(scene, "Sphere", { 0.8f, 0.1f, 0 }), 0.5f);

  const auto cylinderFirst = collisions::findContact(*cylinder, *sphere);
  ASSERT_TRUE(cylinderFirst.has_value());
  expectNear("mtv", cylinderFirst->minimumTranslationVector, { -0.2f, 0, 0 }, converged);

  const auto sphereFirst = collisions::findContact(*sphere, *cylinder);
  ASSERT_TRUE(sphereFirst.has_value());
  expectNear("swapped mtv", sphereFirst->minimumTranslationVector, { 0.2f, 0, 0 }, converged);

  EXPECT_TRUE(collisions::intersects(*cylinder, *sphere));
  EXPECT_TRUE(collisions::intersects(*sphere, *cylinder));

  moveTo(*sphere, { 1.2f, 0.1f, 0 });
  EXPECT_FALSE(collisions::findContact(*cylinder, *sphere).has_value());
  EXPECT_FALSE(collisions::intersects(*cylinder, *sphere));
}

TEST(CylinderNarrowPhase, ASphereAboveACapRestsOnTheCapNotTheRim)
{
  const auto scene = fixtures::makeScene();
  const auto cylinder = cylinderAt(scene, { 0, 0, 0 });
  const auto sphere = fixtures::addSphereCollider(addObject(scene, "Sphere", { 0, 0.9f, 0 }), 0.5f);

  const auto contact = collisions::findContact(*cylinder, *sphere);
  ASSERT_TRUE(contact.has_value());
  expectNear("mtv", contact->minimumTranslationVector, { 0, -0.1f, 0 }, converged);
  expectNear("point", contact->point, { 0, 0.4f, 0 }, converged);

  // A sphere just past the rim, level with the cap, only meets the rim's edge: farther than a radius from it.
  moveTo(*sphere, { 0.9f, 0.9f, 0 });
  EXPECT_FALSE(collisions::findContact(*cylinder, *sphere).has_value());
  moveTo(*sphere, { 0.7f, 0.7f, 0 });
  EXPECT_TRUE(collisions::findContact(*cylinder, *sphere).has_value());
}

TEST(CylinderNarrowPhase, ACapsuleBesideACylinderTouchesAlongTheSide)
{
  const auto scene = fixtures::makeScene();
  const auto cylinder = cylinderAt(scene, { 0, 0, 0 });
  const auto capsule = fixtures::addCapsuleCollider(addObject(scene, "Capsule", { 0.8f, 0, 0 }), 0.5f, 2.0f);

  const auto contact = collisions::findContact(*cylinder, *capsule);
  ASSERT_TRUE(contact.has_value());
  expectNear("mtv", contact->minimumTranslationVector, { -0.2f, 0, 0 }, converged);
  ASSERT_EQ(contact->pointCount, 2);
  for (std::size_t i = 0; i < contact->pointCount; ++i)
  {
    EXPECT_NEAR(contact->points[i].x, 0.5f, converged);
  }

  const auto swapped = collisions::findContact(*capsule, *cylinder);
  ASSERT_TRUE(swapped.has_value());
  expectNear("swapped mtv", swapped->minimumTranslationVector, { 0.2f, 0, 0 }, converged);

  moveTo(*capsule, { 1.2f, 0, 0 });
  EXPECT_FALSE(collisions::findContact(*cylinder, *capsule).has_value());
  EXPECT_FALSE(collisions::intersects(*capsule, *cylinder));
}

TEST(CylinderNarrowPhase, CylindersCapOnCapTouchAtFourPoints)
{
  const auto scene = fixtures::makeScene();
  const auto lower = cylinderAt(scene, { 0, 0, 0 });
  const auto upper = cylinderAt(scene, { 0, 0.95f, 0 });

  const auto contact = collisions::findContact(*lower, *upper);
  ASSERT_TRUE(contact.has_value());
  EXPECT_NEAR(contact->depth(), 0.05f, converged);
  expectNear("mtv", contact->minimumTranslationVector, { 0, -0.05f, 0 }, converged);
  ASSERT_EQ(contact->pointCount, 4);
  expectOnRim(*contact, { 0, 0, 0 }, 0.5f);

  const auto swapped = collisions::findContact(*upper, *lower);
  ASSERT_TRUE(swapped.has_value());
  EXPECT_EQ(swapped->pointCount, 4);

  moveTo(*upper, { 0, 1.2f, 0 });
  EXPECT_FALSE(collisions::findContact(*lower, *upper).has_value());
  EXPECT_FALSE(collisions::intersects(*lower, *upper));
}

TEST(CylinderNarrowPhase, ParallelCylindersSideBySideTouchAlongALine)
{
  const auto scene = fixtures::makeScene();
  const auto first = cylinderAt(scene, { 0, 0, 0 });
  const auto second = cylinderAt(scene, { 0.9f, 0.3f, 0 });

  const auto contact = collisions::findContact(*first, *second);
  ASSERT_TRUE(contact.has_value());
  expectNear("mtv", contact->minimumTranslationVector, { -0.1f, 0, 0 }, converged);
  ASSERT_EQ(contact->pointCount, 2);

  std::vector<float> heights{ contact->points[0].y, contact->points[1].y };
  std::ranges::sort(heights);
  EXPECT_NEAR(heights[0], -0.5f, converged);
  EXPECT_NEAR(heights[1], 0.5f, converged);
  EXPECT_NEAR(contact->points[0].x, 0.5f, converged);
  EXPECT_NEAR(contact->points[1].x, 0.5f, converged);

  moveTo(*second, { 1.2f, 0.3f, 0 });
  EXPECT_FALSE(collisions::findContact(*first, *second).has_value());
}

TEST(CylinderNarrowPhase, ACylinderStandingOnAHullTouchesAcrossTheCap)
{
  const auto scene = fixtures::makeScene();
  const auto hull = cubeHull(scene);
  const auto cylinder = cylinderAt(scene, { 0, 1.45f, 0 });

  const auto cylinderFirst = collisions::findContact(*cylinder, *hull);
  ASSERT_TRUE(cylinderFirst.has_value());
  EXPECT_NEAR(cylinderFirst->depth(), 0.05f, converged);
  EXPECT_GT(cylinderFirst->normal().y, 0.99f);
  EXPECT_EQ(cylinderFirst->pointCount, 4);

  const auto hullFirst = collisions::findContact(*hull, *cylinder);
  ASSERT_TRUE(hullFirst.has_value());
  EXPECT_LT(hullFirst->normal().y, -0.99f);
  EXPECT_EQ(hullFirst->pointCount, 4);

  moveTo(*cylinder, { 0, 1.7f, 0 });
  EXPECT_FALSE(collisions::findContact(*cylinder, *hull).has_value());
  EXPECT_FALSE(collisions::intersects(*hull, *cylinder));
}

TEST(CylinderNarrowPhase, TheContactPointsOfARestingCylinderDoNotWanderWithATinyTilt)
{
  const auto scene = fixtures::makeScene();
  const auto box = groundBox(scene);
  const auto level = cylinderAt(scene, { 0, 1.45f, 0 });
  const auto tilted = cylinderAt(scene, { 0, 1.45f, 0 }, { 0.01f, 0, 0 });

  const auto levelContact = collisions::findContact(*level, *box);
  const auto tiltedContact = collisions::findContact(*tilted, *box);
  ASSERT_TRUE(levelContact.has_value());
  ASSERT_TRUE(tiltedContact.has_value());
  ASSERT_EQ(levelContact->pointCount, 4);
  ASSERT_EQ(tiltedContact->pointCount, 4);

  const auto levelPoints = sortedPoints(*levelContact);
  const auto tiltedPoints = sortedPoints(*tiltedContact);
  for (std::size_t i = 0; i < 4; ++i)
  {
    expectNear("point", tiltedPoints[i], levelPoints[i], 2e-3f);
  }
}

TEST(CylinderNarrowPhase, FindContactAndIntersectsAgreeAcrossASweepOfOffsets)
{
  const auto scene = fixtures::makeScene();
  const auto cylinder = cylinderAt(scene, { 0, 0, 0 });
  const auto other = cylinderAt(scene, { 0, 0, 0 }, { 0, 0, 90 });
  const auto sphere = fixtures::addSphereCollider(addObject(scene, "Sphere", { 0, 0, 0 }), 0.5f);

  bool sawContact = false;
  bool sawGap = false;

  for (int step = 0; step <= 20; ++step)
  {
    const float offset = 0.13f * static_cast<float>(step);
    moveTo(*other, { 0.1f, offset, 0.3f });
    moveTo(*sphere, { offset, 0.4f, 0.1f });

    EXPECT_EQ(collisions::findContact(*cylinder, *other).has_value(), collisions::intersects(*cylinder, *other));
    EXPECT_EQ(collisions::findContact(*cylinder, *sphere).has_value(), collisions::intersects(*cylinder, *sphere));

    sawContact |= collisions::intersects(*cylinder, *other);
    sawGap |= !collisions::intersects(*cylinder, *other);
  }

  EXPECT_TRUE(sawContact);
  EXPECT_TRUE(sawGap);
}
