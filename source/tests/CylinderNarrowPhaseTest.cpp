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
#include <glm/trigonometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <cmath>
#include <limits>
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

  // The manifold point reaching deepest, or the contact's point when it has no manifold.
  glm::vec3 deepestPointOf(const collisions::Contact& contact)
  {
    if (contact.pointCount == 0)
    {
      return contact.point;
    }

    std::size_t deepest = 0;
    for (std::size_t i = 1; i < contact.pointCount; ++i)
    {
      if (contact.depthAt(i) > contact.depthAt(deepest))
      {
        deepest = i;
      }
    }

    return contact.points[deepest];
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

// On a ramp the lowest rim point sits a few degrees round the rim from a fixed cap sample; that sample is the same
// contact and must not become a third point loading one end twice.
TEST(CylinderNarrowPhase, ACylinderLyingOnARampTouchesOnceAtEachEndWhateverTheSlope)
{
  for (const float slope : { 0.0f, 4.0f, 8.0f, 12.0f, 20.0f })
  {
    SCOPED_TRACE(slope);
    const auto scene = fixtures::makeScene();
    const auto rampObject = addObject(scene, "Ramp", { 0, 0, 0 });
    fixtures::transformOf(rampObject)->setRotation({ 0, 0, slope });
    const auto ramp = fixtures::addBoxCollider(rampObject);

    const float radians = glm::radians(slope);
    const glm::vec3 up(-std::sin(radians), std::cos(radians), 0.0f);
    const auto cylinder = cylinderAt(scene, up * 1.45f, { 90, 0, 0 });

    const auto contact = collisions::findContact(*cylinder, *ramp);
    ASSERT_TRUE(contact.has_value());
    EXPECT_GT(glm::dot(contact->normal(), up), 0.99f);
    ASSERT_EQ(contact->pointCount, 2);

    const auto points = sortedPoints(*contact);
    EXPECT_NEAR(std::abs(points[0].z - points[1].z), 1.0f, converged);
  }
}

TEST(CylinderNarrowPhase, ATiltedCylinderPutsItsDeepestPointAtTheLowestRimPointWhateverTheRoll)
{
  const auto scene = fixtures::makeScene();
  const auto box = groundBox(scene);

  // At 45 degrees the lowest point is 0.5 * cos + 0.5 * sin = 0.7071 below the center, whichever way it is turned
  // about its own axis (a turn about y leaves the tilt alone).
  for (const float yaw : { 0.0f, 30.0f, 77.0f })
  {
    SCOPED_TRACE(::testing::Message() << "yaw " << yaw);

    const auto cylinder = cylinderAt(scene, { 0, 1.65f, 0 }, { 0, yaw, 45 });

    const auto contact = collisions::findContact(*cylinder, *box);
    ASSERT_TRUE(contact.has_value());
    EXPECT_GT(contact->normal().y, 0.99f);
    EXPECT_LE(contact->pointCount, 3);
    EXPECT_NEAR(deepestPointOf(*contact).y, 1.65f - 0.7071f, 3e-2f);
  }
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
  EXPECT_NEAR(contact->point.x, 0.45f, 0.06f);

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

TEST(CylinderNarrowPhase, ParallelCylindersSideBySideTouchAtBothEndsOfTheirOverlap)
{
  const auto scene = fixtures::makeScene();
  const auto first = cylinderAt(scene, { 0, 0, 0 });
  const auto second = cylinderAt(scene, { 0.9f, 0.3f, 0 });

  // The side lines run y in [-0.5, 0.5] and [-0.2, 0.8], so they share y in [-0.2, 0.5].
  for (const bool firstOrder : { true, false })
  {
    const auto contact = firstOrder ? collisions::findContact(*first, *second)
                                    : collisions::findContact(*second, *first);
    ASSERT_TRUE(contact.has_value());
    expectNear("mtv", contact->minimumTranslationVector, firstOrder ? glm::vec3(-0.1f, 0, 0) : glm::vec3(0.1f, 0, 0),
               converged);
    ASSERT_EQ(contact->pointCount, 2);

    const auto found = contact->contactPoints();
    auto points = std::vector<glm::vec3>(found.begin(), found.end());
    std::ranges::sort(points, [](const glm::vec3& a, const glm::vec3& b) { return a.y < b.y; });
    EXPECT_NEAR(points[0].y, -0.2f, converged);
    EXPECT_NEAR(points[1].y, 0.5f, converged);
    for (const auto& point : points)
    {
      // The clip lays the points on the reference side's touching line: x = 0.5 on the first, 0.4 on the second.
      EXPECT_NEAR(point.x, firstOrder ? 0.5f : 0.4f, converged);
      EXPECT_NEAR(point.z, 0.0f, converged);
    }
  }

  moveTo(*second, { 1.2f, 0.3f, 0 });
  EXPECT_FALSE(collisions::findContact(*first, *second).has_value());
}

TEST(CylinderNarrowPhase, ACapsuleBesideALyingCylinderTouchesAtBothEndsOfTheirOverlap)
{
  const auto scene = fixtures::makeScene();
  const auto cylinder = cylinderAt(scene, { 0, 0, 0 });
  const auto capsule = fixtures::addCapsuleCollider(addObject(scene, "Capsule", { 0.8f, 0.3f, 0 }), 0.5f, 2.0f);

  // The cylinder's side line runs y in [-0.5, 0.5] and the capsule's core y in [-0.2, 0.8].
  for (const bool cylinderFirst : { true, false })
  {
    const auto contact = cylinderFirst ? collisions::findContact(*cylinder, *capsule)
                                       : collisions::findContact(*capsule, *cylinder);
    ASSERT_TRUE(contact.has_value());
    ASSERT_EQ(contact->pointCount, 2);

    const auto found = contact->contactPoints();
    auto points = std::vector<glm::vec3>(found.begin(), found.end());
    std::ranges::sort(points, [](const glm::vec3& a, const glm::vec3& b) { return a.y < b.y; });
    EXPECT_NEAR(points[0].y, -0.2f, converged);
    EXPECT_NEAR(points[1].y, 0.5f, converged);
  }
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

TEST(CylinderNarrowPhase, AThinRodLyingOnABoxTouchesAtOneEndEach)
{
  const auto scene = fixtures::makeScene();
  const auto box = groundBox(scene);
  const auto rodObject = addObject(scene, "Rod", { 0, 1.01f, 0 });
  fixtures::transformOf(rodObject)->setRotation({ 0, 0, 90 });
  const auto rod = fixtures::addCylinderCollider(rodObject, 0.03f, 1.0f);

  const auto contact = collisions::findContact(*rod, *box);
  ASSERT_TRUE(contact.has_value());
  EXPECT_GT(contact->normal().y, 0.99f);
  ASSERT_EQ(contact->pointCount, 2);

  const auto points = sortedPoints(*contact);
  EXPECT_NEAR(points[0].x, -0.5f, converged);
  EXPECT_NEAR(points[1].x, 0.5f, converged);
}

TEST(CylinderNarrowPhase, ALargeDiscStandingOnABoxTouchesAtFourRimPoints)
{
  const auto scene = fixtures::makeScene();
  const auto box = fixtures::addBoxCollider(addObject(scene, "Ground", { 0, 0, 0 }, { 20, 1, 20 }));
  const auto disc = fixtures::addCylinderCollider(addObject(scene, "Disc", { 0, 1.23f, 0 }), 5.0f, 0.5f);

  const auto contact = collisions::findContact(*disc, *box);
  ASSERT_TRUE(contact.has_value());
  EXPECT_GT(contact->normal().y, 0.99f);
  ASSERT_EQ(contact->pointCount, 4);
  for (std::size_t i = 0; i < contact->pointCount; ++i)
  {
    EXPECT_NEAR(glm::length(glm::vec2(contact->points[i].x, contact->points[i].z)), 5.0f, 5e-2f);
  }
}

TEST(CylinderNarrowPhase, ASmallAndALargeCylinderBothCountAHalfDegreeTiltAsStandingOnTheCap)
{
  const auto scene = fixtures::makeScene();
  const auto box = fixtures::addBoxCollider(addObject(scene, "Ground", { 0, 0, 0 }, { 20, 1, 20 }));

  const auto smallObject = addObject(scene, "Small", { 0, 1.45f, 0 });
  const auto largeObject = addObject(scene, "Large", { 0, 1.48f, 0 });
  fixtures::transformOf(smallObject)->setRotation({ 0.5f, 0, 0 });
  fixtures::transformOf(largeObject)->setRotation({ 0.5f, 0, 0 });
  const auto small = fixtures::addCylinderCollider(smallObject, 0.5f, 1.0f);
  const auto large = fixtures::addCylinderCollider(largeObject, 5.0f, 1.0f);

  const auto smallContact = collisions::findContact(*small, *box);
  const auto largeContact = collisions::findContact(*large, *box);
  ASSERT_TRUE(smallContact.has_value());
  ASSERT_TRUE(largeContact.has_value());
  EXPECT_EQ(smallContact->pointCount, 4);
  EXPECT_EQ(largeContact->pointCount, 4);
}

TEST(CylinderNarrowPhase, ATiltedStandingCylinderGivesTheOverlapToItsDeepestPoint)
{
  const auto scene = fixtures::makeScene();
  const auto box = groundBox(scene);
  const auto cylinder = cylinderAt(scene, { 0, 1.45f, 0 }, { 0.5f, 0, 0 });

  const auto contact = collisions::findContact(*cylinder, *box);
  ASSERT_TRUE(contact.has_value());
  ASSERT_EQ(contact->pointCount, 4);

  float deepest = std::numeric_limits<float>::lowest();
  for (std::size_t i = 0; i < contact->pointCount; ++i)
  {
    deepest = std::max(deepest, contact->depthAt(i));
  }

  // The lowest rim point is 0.5 cos + 0.5 sin below the center at 0.5 degrees.
  const float penetration = 1.0f - (1.45f - 0.5f * std::cos(glm::radians(0.5f)) - 0.5f * std::sin(glm::radians(0.5f)));
  EXPECT_NEAR(deepest, contact->overlap(), 1e-4f);
  EXPECT_NEAR(contact->overlap(), penetration, 1e-2f);
}

TEST(CylinderNarrowPhase, AScaledCylinderWithAnotherRadiusTouchesOnItsWorldRim)
{
  const auto scene = fixtures::makeScene();
  const auto box = groundBox(scene);
  // Scaled by 2 in every axis: radius 0.5 and half height 1 in the world.
  const auto cylinder = fixtures::addCylinderCollider(addObject(scene, "Scaled", { 0, 1.95f, 0 }, { 2, 2, 2 }),
                                                      0.25f, 1.0f);

  const auto contact = collisions::findContact(*cylinder, *box);
  ASSERT_TRUE(contact.has_value());
  ASSERT_EQ(contact->pointCount, 4);
  expectOnRim(*contact, { 0, 0, 0 }, 0.95f);
}

TEST(CylinderNarrowPhase, AnOffsetStackKeepsItsPointsWithinBothCapsAtEveryAzimuthInEitherOrder)
{
  for (const float azimuth : { 0.0f, 22.5f, 45.0f, 100.0f })
  {
    SCOPED_TRACE(::testing::Message() << "azimuth " << azimuth);

    const auto scene = fixtures::makeScene();
    const auto lower = cylinderAt(scene, { 0, 0, 0 });
    const float turn = glm::radians(azimuth);
    const glm::vec3 offset(0.8f * std::cos(turn), 0.0f, 0.8f * std::sin(turn));
    const auto upper = cylinderAt(scene, glm::vec3(0, 0.95f, 0) + offset);

    const auto lowerFirst = collisions::findContact(*lower, *upper);
    const auto upperFirst = collisions::findContact(*upper, *lower);
    ASSERT_TRUE(lowerFirst.has_value());
    ASSERT_TRUE(upperFirst.has_value());
    EXPECT_GE(lowerFirst->pointCount, 1);

    for (const auto* contact : { &*lowerFirst, &*upperFirst })
    {
      for (const auto& point : contact->contactPoints())
      {
        EXPECT_LE(glm::length(glm::vec2(point.x, point.z)), 0.5f + 1e-3f);
        EXPECT_LE(glm::length(glm::vec2(point.x - offset.x, point.z - offset.z)), 0.5f + 1e-3f);
      }
    }
  }
}

TEST(CylinderNarrowPhase, ACapsuleStandingOnACylinderCapTouchesAtItsTip)
{
  const auto scene = fixtures::makeScene();
  const auto cylinder = cylinderAt(scene, { 0, 0, 0 });
  // Radius 0.5 and height 2: the tip is 1 above the center, so the center sits at 0.45 + 1 - 0.05.
  const auto capsule = fixtures::addCapsuleCollider(addObject(scene, "Capsule", { 0.1f, 0.95f, 0.2f }), 0.5f, 2.0f);

  const auto contact = collisions::findContact(*cylinder, *capsule);
  ASSERT_TRUE(contact.has_value());
  EXPECT_LT(contact->normal().y, -0.99f);
  EXPECT_EQ(contact->pointCount, 0);
  EXPECT_NEAR(contact->point.x, 0.1f, 5e-2f);
  EXPECT_NEAR(contact->point.z, 0.2f, 5e-2f);

  const auto swapped = collisions::findContact(*capsule, *cylinder);
  ASSERT_TRUE(swapped.has_value());
  EXPECT_NEAR(swapped->point.x, 0.1f, 5e-2f);
  EXPECT_NEAR(swapped->point.z, 0.2f, 5e-2f);
}

TEST(CylinderNarrowPhase, ACapsuleLyingAcrossACylinderCapTouchesAlongItsLineInsideTheCap)
{
  const auto scene = fixtures::makeScene();
  const auto cylinder = cylinderAt(scene, { 0, 0, 0 });
  const auto object = addObject(scene, "Capsule", { 0, 0.95f, 0 });
  fixtures::transformOf(object)->setRotation({ 0, 0, 90 });
  // The core is 1 long along x, centered at x = 0.6: it runs from 0.1 to 1.1, so its far end is past the cap's rim.
  const auto capsule = fixtures::addCapsuleCollider(object, 0.5f, 2.0f);
  moveTo(*capsule, { 0.6f, 0.95f, 0 });

  const auto contact = collisions::findContact(*cylinder, *capsule);
  ASSERT_TRUE(contact.has_value());
  ASSERT_GE(contact->pointCount, 1);
  for (const auto& point : contact->contactPoints())
  {
    EXPECT_LE(glm::length(glm::vec2(point.x, point.z)), 0.5f + 1e-3f);
    EXPECT_NEAR(point.z, 0.0f, 5e-2f);
  }
}

TEST(CylinderNarrowPhase, CrossedLyingCylindersTouchAtOnePoint)
{
  const auto scene = fixtures::makeScene();
  const auto lower = cylinderAt(scene, { 0, 0, 0 }, { 0, 0, 90 });
  const auto upper = cylinderAt(scene, { 0, 0.95f, 0 }, { 90, 0, 0 });

  const auto contact = collisions::findContact(*lower, *upper);
  ASSERT_TRUE(contact.has_value());
  EXPECT_EQ(contact->pointCount, 0);
  EXPECT_NEAR(contact->point.x, 0.0f, 5e-2f);
  EXPECT_NEAR(contact->point.z, 0.0f, 5e-2f);

  // The control: turned parallel to the lower one, the same pair is held at two points.
  upper->getOwner()->getComponent<Transform>(ComponentType::transform)->setRotation({ 0, 0, 90 });
  const auto parallel = collisions::findContact(*lower, *upper);
  ASSERT_TRUE(parallel.has_value());
  EXPECT_EQ(parallel->pointCount, 2);
}

namespace {
  // How far a point is outside the solid cylinder, zero inside it.
  float distanceToCylinder(CylinderCollider& cylinder, const glm::vec3& point)
  {
    const auto offset = point - cylinder.getPosition();
    const auto axis = cylinder.getAxis();
    const float along = glm::dot(offset, axis);
    const float across = glm::length(offset - along * axis);

    return glm::length(glm::vec2(std::max(std::fabs(along) - cylinder.getHalfHeight(), 0.0f),
                                 std::max(across - cylinder.getRadius(), 0.0f)));
  }

  void expectTiltedStackStaysOnBothSurfaces(const float baseRadius)
  {
    for (const int tilt : { 0, 1, 2, 5, 10, 20, 30, 40 })
    {
      SCOPED_TRACE(::testing::Message() << "tilt " << tilt << " base radius " << baseRadius);

      const auto scene = fixtures::makeScene();
      const auto lower = fixtures::addCylinderCollider(addObject(scene, "Lower", { 0, 0, 0 }), baseRadius, 1.0f);
      const float radians = glm::radians(static_cast<float>(tilt));
      // The tilted cylinder's lowest rim point sits 0.005 below the lower cap's plane.
      const float height = 0.5f - 0.005f + 0.5f * std::cos(radians) + 0.5f * std::sin(radians);
      const auto upperObject = addObject(scene, "Upper", { 0, height, 0 });
      fixtures::transformOf(upperObject)->setRotation({ static_cast<float>(tilt), 0, 0 });
      const auto upper = fixtures::addCylinderCollider(upperObject, 0.5f, 1.0f);

      for (const bool lowerFirst : { true, false })
      {
        const auto contact = lowerFirst ? collisions::findContact(*lower, *upper)
                                        : collisions::findContact(*upper, *lower);
        ASSERT_TRUE(contact.has_value());

        const auto points = contact->contactPoints();
        EXPECT_LE(points.size(), 4u);
        if (tilt == 0)
        {
          EXPECT_EQ(points.size(), 4u);
        }

        for (const auto& point : points)
        {
          // The clip lays the points on the lower cap's plane, up to 2 r sin(tilt) off a barely tilted upper cap.
          EXPECT_LT(distanceToCylinder(*upper, point), 2e-2f);
          EXPECT_LT(distanceToCylinder(*lower, point), 1e-2f);
        }
      }
    }
  }
}

TEST(CylinderNarrowPhase, ATiltedCylinderOnAnEqualCapTouchesOnlyWhereItsSurfaceMeetsTheCap)
{
  expectTiltedStackStaysOnBothSurfaces(0.5f);
}

TEST(CylinderNarrowPhase, ATiltedCylinderOnALargeCapTouchesOnlyWhereItsSurfaceMeetsTheCap)
{
  expectTiltedStackStaysOnBothSurfaces(5.0f);
}

namespace {
  // The distance to the solid capsule or cylinder, zero inside it.
  float distanceToSolid(Collider& collider, const glm::vec3& point)
  {
    if (collider.getColliderType() == ColliderType::cylinderCollider)
    {
      return distanceToCylinder(dynamic_cast<CylinderCollider&>(collider), point);
    }

    auto& capsule = dynamic_cast<CapsuleCollider&>(collider);
    const auto segment = capsule.getSegment();
    const auto line = segment.end - segment.start;
    const float t = std::clamp(glm::dot(point - segment.start, line) / glm::dot(line, line), 0.0f, 1.0f);

    return std::max(glm::distance(point, segment.start + line * t) - capsule.getRadius(), 0.0f);
  }
}

namespace {
  // Horizontal tilts of the given size toward each side of both horizontal axes.
  std::vector<glm::vec3> tiltsOf(const float degrees)
  {
    return { { degrees, 0, 0 }, { -degrees, 0, 0 }, { 0, 0, degrees }, { 0, 0, -degrees } };
  }
}

TEST(CylinderNarrowPhase, AnOffsetTiltedCylinderOnALargeCapKeepsEveryPointOnBothSolidsInEitherOrder)
{
  for (const float tilt : { 1.3f, 1.5f, 1.7f })
  {
    for (const float azimuth : { 45.0f, 225.0f })
    {
      for (const auto& rotation : tiltsOf(tilt))
      {
        SCOPED_TRACE(::testing::Message() << "tilt " << rotation.x << " " << rotation.z << " azimuth " << azimuth);

        const auto scene = fixtures::makeScene();
        const auto lower = fixtures::addCylinderCollider(addObject(scene, "Lower", { 0, 0, 0 }), 10.0f, 1.0f);
        // The tilted cylinder, 0.5 wide and 2 tall, is 8.5 off the base's center and 0.005 into its top.
        const float height = 0.5f - 0.005f + 1.0f * std::cos(glm::radians(tilt)) + 0.5f * std::sin(glm::radians(tilt));
        const float turn = glm::radians(azimuth);
        const auto upperObject = addObject(scene, "Upper", { 8.5f * std::cos(turn), height, 8.5f * std::sin(turn) });
        fixtures::transformOf(upperObject)->setRotation(rotation);
        const auto upper = fixtures::addCylinderCollider(upperObject, 0.5f, 2.0f);

        for (const bool lowerFirst : { true, false })
        {
          const auto contact = lowerFirst ? collisions::findContact(*lower, *upper)
                                          : collisions::findContact(*upper, *lower);
          ASSERT_TRUE(contact.has_value());
          ASSERT_GE(contact->contactPoints().size(), 1u);

          const float tolerance = contact->overlap() + 0.02f * 0.5f + 1e-3f;
          for (const auto& point : contact->contactPoints())
          {
            EXPECT_LE(distanceToSolid(*lower, point), tolerance);
            EXPECT_LE(distanceToSolid(*upper, point), tolerance);
          }
        }
      }
    }
  }
}

TEST(CylinderNarrowPhase, AnOffsetBarelyTiltedStandingCylinderKeepsItsPointsOnTheLowerCapPlane)
{
  for (const float offset : { 9.6f, 9.9f, 10.2f })
  {
    for (const auto& rotation : tiltsOf(1.0f))
    {
      SCOPED_TRACE(::testing::Message() << "offset " << offset << " tilt " << rotation.x << " " << rotation.z);

      const auto scene = fixtures::makeScene();
      const auto lower = fixtures::addCylinderCollider(addObject(scene, "Lower", { 0, 0, 0 }), 10.0f, 1.0f);
      const auto upperObject = addObject(scene, "Upper", { offset, 0.99f, 0 });
      fixtures::transformOf(upperObject)->setRotation(rotation);
      const auto upper = fixtures::addCylinderCollider(upperObject, 0.5f, 1.0f);

      for (const bool lowerFirst : { true, false })
      {
        const auto contact = lowerFirst ? collisions::findContact(*lower, *upper)
                                        : collisions::findContact(*upper, *lower);
        ASSERT_TRUE(contact.has_value());
        ASSERT_GE(contact->contactPoints().size(), 1u);

        for (const auto& point : contact->contactPoints())
        {
          EXPECT_NEAR(point.y, 0.5f, 2e-2f);
          EXPECT_LE(glm::length(glm::vec2(point.x, point.z)), 10.0f + 1e-3f);
        }
      }
    }
  }
}
