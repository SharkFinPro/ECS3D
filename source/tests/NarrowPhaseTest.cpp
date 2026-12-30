#include <gtest/gtest.h>

#include "TestPrinters.h"
#include "collisions/NarrowPhase.h"
#include "objects/Object.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/BoxCollider.h"
#include "objects/components/collisions/ConvexMeshCollider.h"
#include "objects/components/collisions/SphereCollider.h"

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace {
  // A collider needs a Transform on the same object to place its geometry; nothing else about the scene
  // matters to the narrow phase. The returned Object is the collider's lifetime anchor - it holds the
  // Transform the collider keeps a weak pointer to, and the raw owner pointer behind it.
  template <typename T>
  std::pair<std::shared_ptr<Object>, std::shared_ptr<T>> makeCollider(const glm::vec3& position,
                                                                      const glm::vec3& scale = glm::vec3(1))
  {
    auto object = std::make_shared<Object>("Collider");
    const auto transform = object->getComponent<Transform>(ComponentType::transform);
    transform->setPosition(position);
    transform->setScale(scale);

    auto collider = std::make_shared<T>();
    object->addComponent(collider);

    return { object, collider };
  }

  void moveTo(const std::shared_ptr<Object>& object, const glm::vec3& position)
  {
    object->getComponent<Transform>(ComponentType::transform)->setPosition(position);
  }

  // EPA converges rather than terminating exactly, and every coordinate has been through a world
  // matrix, so nothing here is compared exactly.
  constexpr float tolerance = 1e-3f;

  void expectNear(const char* what, const glm::vec3& actual, const glm::vec3& expected)
  {
    SCOPED_TRACE(::testing::Message()
                 << what
                 << ": expected (" << expected.x << ", " << expected.y << ", " << expected.z << ")"
                 << ", got (" << actual.x << ", " << actual.y << ", " << actual.z << ")");

    EXPECT_NEAR(actual.x, expected.x, tolerance);
    EXPECT_NEAR(actual.y, expected.y, tolerance);
    EXPECT_NEAR(actual.z, expected.z, tolerance);
  }

  // The sphere must sit so its surface facing the other collider is at expected, whichever of the two comes first.
  void expectSphereContactPoint(Collider& other, SphereCollider& sphere, const glm::vec3& expected)
  {
    constexpr float curvedTolerance = 1e-2f;

    for (const bool sphereFirst : { false, true })
    {
      SCOPED_TRACE(sphereFirst ? "sphere first" : "sphere second");

      const auto contact = sphereFirst ? collisions::findContact(sphere, other)
                                       : collisions::findContact(other, sphere);
      ASSERT_TRUE(contact.has_value());

      EXPECT_NEAR(contact->point.x, expected.x, curvedTolerance);
      EXPECT_NEAR(contact->point.y, expected.y, curvedTolerance);
      EXPECT_NEAR(contact->point.z, expected.z, curvedTolerance);
      EXPECT_NEAR(glm::distance(contact->point, sphere.getPosition()), sphere.getRadius(), tolerance);
    }
  }
}

// A box collider is the unit box [-1,1]^3 through its world matrix, so at scale 1 a box centered on the
// origin spans -1 to 1 on every axis. Every depth below is built on that.

TEST(NarrowPhase, ReportsNoContactForBoxesThatDoNotOverlap)
{
  const auto [firstObject, first] = makeCollider<BoxCollider>({ 0, 0, 0 });
  const auto [secondObject, second] = makeCollider<BoxCollider>({ 5, 0, 0 });

  EXPECT_FALSE(collisions::findContact(*first, *second).has_value());
  EXPECT_FALSE(collisions::intersects(*first, *second));

  // The control: the same pair, moved into contact. Without it this test would pass just as well
  // against a narrow phase that had stopped detecting anything at all.
  moveTo(secondObject, { 1.5f, 0, 0 });

  EXPECT_TRUE(collisions::findContact(*first, *second).has_value());
  EXPECT_TRUE(collisions::intersects(*first, *second));
}

TEST(NarrowPhase, MeasuresBoxPenetrationDepthAlongTheShallowestAxis)
{
  const auto [firstObject, first] = makeCollider<BoxCollider>({ 0, 0, 0 });

  // Spans 0.5 to 2.5 on x and -1 to 1 on the other two, so it overlaps the first box by 0.5 on x and by
  // the full 2 on y and z. EPA has to find the x face rather than one of the deeper ones.
  const auto [secondObject, second] = makeCollider<BoxCollider>({ 1.5f, 0, 0 });

  const auto contact = collisions::findContact(*first, *second);
  ASSERT_TRUE(contact.has_value());

  EXPECT_NEAR(contact->depth(), 0.5f, tolerance);
  expectNear("normal", contact->normal(), { -1, 0, 0 });
}

TEST(NarrowPhase, PointsTheNormalAwayFromTheOtherColliderWhicheverSideItIsOn)
{
  const auto [firstObject, first] = makeCollider<BoxCollider>({ 0, 0, 0 });
  const auto [secondObject, second] = makeCollider<BoxCollider>({ -1.5f, 0, 0 });

  // Mirrored, so the sign convention is pinned rather than confirmed once on a side where it could have
  // been either way round.
  const auto contact = collisions::findContact(*first, *second);
  ASSERT_TRUE(contact.has_value());

  EXPECT_NEAR(contact->depth(), 0.5f, tolerance);
  expectNear("normal", contact->normal(), { 1, 0, 0 });
}

TEST(NarrowPhase, TakesTheOverlapFromTheScaledBoxNotTheUnitOne)
{
  const auto [firstObject, first] = makeCollider<BoxCollider>({ 0, 0, 0 }, { 3, 1, 1 });

  // The first box now spans -3 to 3 on x, so a unit box spanning 1.5 to 3.5 overlaps it by 1.5 - which
  // is only true if the scale reached the support function. Unscaled the pair would not touch at all.
  const auto [secondObject, second] = makeCollider<BoxCollider>({ 2.5f, 0, 0 });

  const auto contact = collisions::findContact(*first, *second);
  ASSERT_TRUE(contact.has_value());

  EXPECT_NEAR(contact->depth(), 1.5f, tolerance);
  expectNear("normal", contact->normal(), { -1, 0, 0 });
}

TEST(NarrowPhase, MeasuresSpherePenetrationFromTheCentersAndRadii)
{
  const auto [firstObject, first] = makeCollider<SphereCollider>({ 0, 0, 0 });
  const auto [secondObject, second] = makeCollider<SphereCollider>({ 1.5f, 0, 0 });

  // Two unit spheres 1.5 apart overlap by 0.5. This pair skips GJK entirely - the sphere-sphere path is
  // closed form - so it is the one case whose depth is arrived at rather than converged on.
  const auto contact = collisions::findContact(*first, *second);
  ASSERT_TRUE(contact.has_value());

  EXPECT_NEAR(contact->depth(), 0.5f, tolerance);
  expectNear("normal", contact->normal(), { -1, 0, 0 });

  // The midpoint of the overlap along the center line: sphere A spans -1 to 1, sphere B spans 0.5 to
  // 2.5, so the overlap is 0.5 to 1 and its midpoint is 0.75. (This used to assert {1, 0, 0} - the first
  // sphere's surface point toward B - which only looked right here because both radii are 1; that
  // formula put an unequal pair's point outside the overlap entirely, which is the defect this change
  // fixes.)
  expectNear("point", contact->point, { 0.75f, 0, 0 });
}

TEST(NarrowPhase, ContactPointForUnequalRadiusSpheresLandsInsideBoth)
{
  const auto [firstObject, first] = makeCollider<SphereCollider>({ 0, 0, 0 });
  const auto [secondObject, second] = makeCollider<SphereCollider>({ 1.5f, 0, 0 });

  // Radii 1 and 2, centers 1.5 apart: the spheres overlap from -0.5 to 1 on x, and neither surface
  // point alone (nor the pre-fix formula) sits inside that range.
  second->setRadius(2.0f);

  const auto contact = collisions::findContact(*first, *second);
  ASSERT_TRUE(contact.has_value());

  // The control this pair exists for: offsetting from the first sphere's center by the *second*
  // sphere's radius (the pre-fix behavior) lands at (2, 0, 0), which is outside both spheres and would
  // fail these checks.
  const auto distanceFromFirst = glm::length(contact->point - first->getPosition());
  const auto distanceFromSecond = glm::length(contact->point - second->getPosition());

  EXPECT_LE(distanceFromFirst, first->getRadius() + tolerance);
  EXPECT_LE(distanceFromSecond, second->getRadius() + tolerance);

  // And exactly the midpoint of that overlap: (-0.5 + 1) / 2 along the center line.
  expectNear("point", contact->point, { 0.25f, 0, 0 });
}

TEST(NarrowPhase, ContactPointForUnequalRadiusSpheresFollowsWhichSphereIsLarger)
{
  const auto [firstObject, first] = makeCollider<SphereCollider>({ 0, 0, 0 });
  const auto [secondObject, second] = makeCollider<SphereCollider>({ 1.5f, 0, 0 });

  // The mirror of the pair above: the first sphere now has radius 2 and the second 1, so the overlap runs
  // from 0.5 to 2 and its midpoint moves to 1.25 rather than 0.25.
  first->setRadius(2.0f);

  const auto contact = collisions::findContact(*first, *second);
  ASSERT_TRUE(contact.has_value());

  expectNear("point", contact->point, { 1.25f, 0, 0 });
}

TEST(NarrowPhase, PushesConcentricSpheresApartAlongY)
{
  const auto [firstObject, first] = makeCollider<SphereCollider>({ 0, 0, 0 });
  const auto [secondObject, second] = makeCollider<SphereCollider>({ 0, 0, 0 });

  // There is no separating direction to normalize here, so the fallback is an arbitrary axis. What
  // matters is that it is not zero: a zero translation would leave the pair welded together forever.
  const auto contact = collisions::findContact(*first, *second);
  ASSERT_TRUE(contact.has_value());

  // The magnitude as well as the direction: half the combined radius is what the fallback produces, and
  // asserting only that it is positive would not notice it shrinking to nearly nothing.
  EXPECT_GT(contact->depth(), 0.0f);
  EXPECT_NEAR(contact->depth(), 1.0f, tolerance);
  expectNear("normal", contact->normal(), { 0, 1, 0 });
}

TEST(NarrowPhase, TreatsSpheresThatOnlyTouchAsApart)
{
  const auto [firstObject, first] = makeCollider<SphereCollider>({ 0, 0, 0 });
  const auto [secondObject, second] = makeCollider<SphereCollider>({ 2, 0, 0 });

  // Exactly the combined radius apart: touching is not overlapping.
  EXPECT_FALSE(collisions::findContact(*first, *second).has_value());

  moveTo(secondObject, { 1.99f, 0, 0 });

  EXPECT_TRUE(collisions::findContact(*first, *second).has_value());
}

TEST(NarrowPhase, MeasuresABoxAgainstASphere)
{
  const auto [firstObject, first] = makeCollider<BoxCollider>({ 0, 0, 0 });

  // A unit sphere centered at 1.5 on x reaches back to 0.5, which is 0.5 inside the box's +x face. A
  // mixed pair goes through GJK/EPA rather than the closed-form sphere path.
  const auto [secondObject, second] = makeCollider<SphereCollider>({ 1.5f, 0, 0 });

  // A box's support points sit on its vertices, so EPA lands on the answer; a sphere's lie anywhere on
  // a curve, so it approaches one. Hence the looser bound on this pair alone.
  constexpr float curvedTolerance = 1e-2f;

  const auto contact = collisions::findContact(*first, *second);
  ASSERT_TRUE(contact.has_value());

  EXPECT_NEAR(contact->depth(), 0.5f, curvedTolerance);
  EXPECT_NEAR(contact->normal().x, -1.0f, curvedTolerance);
  EXPECT_NEAR(contact->normal().y, 0.0f, curvedTolerance);
  EXPECT_NEAR(contact->normal().z, 0.0f, curvedTolerance);
}

TEST(NarrowPhase, ContactPointForABoxAgainstASphereLandsOnTheSphereSurface)
{
  const auto [firstObject, first] = makeCollider<BoxCollider>({ 0, 0, 0 });
  const auto [secondObject, second] = makeCollider<SphereCollider>({ 1.5f, 0, 0 });

  const auto contact = collisions::findContact(*first, *second);
  ASSERT_TRUE(contact.has_value());

  // The control: a point that ignored the radius entirely (e.g. the box's own surface) would not sit at
  // this distance from the sphere's center.
  const auto distanceFromSphereCenter = glm::length(contact->point - second->getPosition());
  EXPECT_NEAR(distanceFromSphereCenter, second->getRadius(), tolerance);
}

TEST(NarrowPhase, ContactPointForABoxAgainstASphereFacesTheBoxRatherThanTheFarPole)
{
  const auto [firstObject, first] = makeCollider<BoxCollider>({ 0, 0, 0 });
  const auto [secondObject, second] = makeCollider<SphereCollider>({ 1.5f, 0, 0 });

  // The box spans -1 to 1 on x, the sphere 0.5 to 2.5, so the overlap is 0.5 to 1. The pre-fix code
  // added the separating direction to the sphere's center instead of subtracting it, landing on the far
  // pole at (2.5, 0, 0) - on the sphere's surface, so the sibling test above would not catch it, but
  // nowhere near the box or the overlap.
  const auto contact = collisions::findContact(*first, *second);
  ASSERT_TRUE(contact.has_value());

  constexpr float curvedTolerance = 1e-2f;

  EXPECT_LE(contact->point.x, 1.0f + curvedTolerance);
  EXPECT_GE(contact->point.x, 0.5f - curvedTolerance);
}

TEST(NarrowPhase, ContactPointForAnOffsetSphereFollowsTheColliderNotTheObject)
{
  const auto [boxObject, box] = makeCollider<BoxCollider>({ 0, 0, 0 });
  const auto [sphereObject, sphere] = makeCollider<SphereCollider>({ 1.5f, -3, 2 });
  sphere->setPosition({ 0, 3, -2 });

  expectSphereContactPoint(*box, *sphere, { 0.5f, 0, 0 });
}

TEST(NarrowPhase, ContactPointForAnOffsetSphereTurnsAndScalesTheOffset)
{
  const auto [boxObject, box] = makeCollider<BoxCollider>({ 0, 0, 0 });

  // The offset scales to (3, 1, -1) and turns to (-1, 3, -1), putting the center at (2.5, 0, 0). The radius takes
  // the largest scale, so it is 2.
  const auto [sphereObject, sphere] = makeCollider<SphereCollider>({ 3.5f, -3, 1 }, { 2, 1, 1 });
  sphereObject->getComponent<Transform>(ComponentType::transform)->setRotation({ 0, 0, 90 });
  sphere->setPosition({ 1.5f, 1, -1 });

  expectSphereContactPoint(*box, *sphere, { 0.5f, 0, 0 });
}

TEST(NarrowPhase, ContactPointForAnOffsetSphereAgainstAHullFollowsTheCollider)
{
  // The default hull is the unit cube, like a default box.
  const auto [hullObject, hull] = makeCollider<ConvexMeshCollider>({ 0, 0, 0 });
  const auto [sphereObject, sphere] = makeCollider<SphereCollider>({ 1.5f, -3, 2 });
  sphere->setPosition({ 0, 3, -2 });

  expectSphereContactPoint(*hull, *sphere, { 0.5f, 0, 0 });
}

TEST(NarrowPhase, DepthGrowsWithTheOverlap)
{
  const auto [firstObject, first] = makeCollider<BoxCollider>({ 0, 0, 0 });
  const auto [secondObject, second] = makeCollider<BoxCollider>({ 1.9f, 0, 0 });

  const auto shallow = collisions::findContact(*first, *second);
  ASSERT_TRUE(shallow.has_value());

  moveTo(secondObject, { 1.0f, 0, 0 });

  const auto deep = collisions::findContact(*first, *second);
  ASSERT_TRUE(deep.has_value());

  // The relation as well as the numbers: a depth that is constant, or that runs backwards, is a defect
  // no single-position assertion above would catch.
  EXPECT_GT(deep->depth(), shallow->depth());
  EXPECT_NEAR(shallow->depth(), 0.1f, tolerance);
  EXPECT_NEAR(deep->depth(), 1.0f, tolerance);
}

TEST(NarrowPhase, TheCheapPredicateAgreesWithTheFullOne)
{
  const auto [firstObject, first] = makeCollider<BoxCollider>({ 0, 0, 0 });
  const auto [secondObject, second] = makeCollider<BoxCollider>({ 0, 0, 0 });

  // intersects is what the sweep runs on every pair and findContact is what the response runs on the
  // pairs it keeps, so the two disagreeing means the sweep records a pair the response will not resolve,
  // or resolves one no event was fired for. On a general pair they share runGjk, so two positions pin as
  // much as a sweep would.
  moveTo(secondObject, { 1.0f, 0, 0 });
  EXPECT_TRUE(collisions::findContact(*first, *second).has_value());
  EXPECT_TRUE(collisions::intersects(*first, *second));

  moveTo(secondObject, { 5.0f, 0, 0 });
  EXPECT_FALSE(collisions::findContact(*first, *second).has_value());
  EXPECT_FALSE(collisions::intersects(*first, *second));
}

TEST(NarrowPhase, TheCheapPredicateAgreesWithTheFullOneOnSpheres)
{
  const auto [firstObject, first] = makeCollider<SphereCollider>({ 0, 0, 0 });
  const auto [secondObject, second] = makeCollider<SphereCollider>({ 0, 0, 0 });

  // Spheres are the pair that needs its own case: they skip GJK, so the two entry points reach the
  // overlap test through separate code rather than through one shared function. This is the only place
  // the two can drift, and it did - the cheap predicate was written as "<" against the other's ">=".
  for (const float x : { 0.0f, 1.0f, 1.99f, 2.0f, 2.01f, 5.0f })
  {
    moveTo(secondObject, { x, 0, 0 });

    SCOPED_TRACE(::testing::Message() << "centers " << x << " apart");
    EXPECT_EQ(collisions::intersects(*first, *second), collisions::findContact(*first, *second).has_value());
  }

  // The control, so the loop cannot be satisfied by both sides answering no everywhere. 2.0 is exactly
  // the combined radius, which is the boundary the two used to straddle.
  moveTo(secondObject, { 1.99f, 0, 0 });
  EXPECT_TRUE(collisions::intersects(*first, *second));

  moveTo(secondObject, { 2.0f, 0, 0 });
  EXPECT_FALSE(collisions::intersects(*first, *second));
}

TEST(NarrowPhase, ASphereOnANegativelyScaledObjectKeepsAPositiveRadius)
{
  const auto [uniformObject, uniform] = makeCollider<SphereCollider>({ 0, 0, 0 }, { -2, -2, -2 });
  const auto [mixedObject, mixed] = makeCollider<SphereCollider>({ 0, 0, 0 }, { -3, 1, 1 });
  const auto [positiveObject, positive] = makeCollider<SphereCollider>({ 0, 0, 0 }, { 2, 2, 2 });

  EXPECT_NEAR(uniform->getRadius(), positive->getRadius(), tolerance);
  EXPECT_NEAR(uniform->getRadius(), 2.0f * uniform->getLocalRadius(), tolerance);
  EXPECT_NEAR(mixed->getRadius(), 3.0f * mixed->getLocalRadius(), tolerance);
}

TEST(NarrowPhase, AMirroredSphereHasAnOrderedBoundingBox)
{
  const auto [object, sphere] = makeCollider<SphereCollider>({ 0, 0, 0 }, { -2, -2, -2 });

  const auto& box = sphere->getBoundingBox();

  EXPECT_LT(box.minX, box.maxX);
  EXPECT_LT(box.minY, box.maxY);
  EXPECT_LT(box.minZ, box.maxZ);
  EXPECT_NEAR(box.maxX - box.minX, 4.0f * sphere->getLocalRadius(), tolerance);
}

TEST(NarrowPhase, MirroredSpheresCollideOnlyWhenTheyOverlap)
{
  const auto [firstObject, first] = makeCollider<SphereCollider>({ 0, 0, 0 }, { -1, -1, -1 });
  const auto [secondObject, second] = makeCollider<SphereCollider>({ 10, 0, 0 }, { -1, -1, -1 });

  EXPECT_FALSE(collisions::intersects(*first, *second));
  EXPECT_FALSE(collisions::findContact(*first, *second).has_value());

  moveTo(secondObject, { 1.5f, 0, 0 });
  EXPECT_TRUE(collisions::intersects(*first, *second));

  const auto contact = collisions::findContact(*first, *second);
  ASSERT_TRUE(contact.has_value());
  EXPECT_NEAR(contact->depth(), 0.5f, tolerance);
}

TEST(NarrowPhase, AWitnessFromIntersectsGivesTheSameContactAsGjk)
{
  const auto [firstObject, first] = makeCollider<BoxCollider>({ 0, 0, 0 });
  const auto [secondObject, second] = makeCollider<BoxCollider>({ 1.5f, 0.3f, 0.2f });

  std::optional<collisions::OverlapWitness> witness;
  ASSERT_TRUE(collisions::intersects(*first, *second, witness));
  ASSERT_TRUE(witness.has_value());

  const auto fresh = collisions::findContact(*first, *second);
  const auto reused = collisions::findContact(*first, *second, witness);
  ASSERT_TRUE(fresh.has_value());
  ASSERT_TRUE(reused.has_value());

  EXPECT_EQ(reused->minimumTranslationVector, fresh->minimumTranslationVector);
  EXPECT_EQ(reused->point, fresh->point);
  ASSERT_EQ(reused->pointCount, fresh->pointCount);
  for (std::uint8_t i = 0; i < fresh->pointCount; ++i)
  {
    EXPECT_EQ(reused->points[i], fresh->points[i]);
  }
}

TEST(NarrowPhase, AWitnessIsIgnoredOnceAColliderMoves)
{
  const auto [firstObject, first] = makeCollider<BoxCollider>({ 0, 0, 0 });
  const auto [secondObject, second] = makeCollider<BoxCollider>({ 1.5f, 0, 0 });

  std::optional<collisions::OverlapWitness> witness;
  ASSERT_TRUE(collisions::intersects(*first, *second, witness));

  moveTo(secondObject, { 10, 0, 0 });

  EXPECT_FALSE(collisions::findContact(*first, *second, witness).has_value());
}

TEST(NarrowPhase, AWitnessIsIgnoredOnceAColliderResizes)
{
  const auto [firstObject, first] = makeCollider<BoxCollider>({ 0, 0, 0 });
  const auto [secondObject, second] = makeCollider<BoxCollider>({ 1.5f, 0, 0 });

  std::optional<collisions::OverlapWitness> witness;
  ASSERT_TRUE(collisions::intersects(*first, *second, witness));

  second->setScale({ 0.1f, 0.1f, 0.1f });

  EXPECT_FALSE(collisions::findContact(*first, *second, witness).has_value());
}

TEST(NarrowPhase, RoundPairsRecordNoWitness)
{
  const auto [firstObject, first] = makeCollider<SphereCollider>({ 0, 0, 0 });
  const auto [secondObject, second] = makeCollider<SphereCollider>({ 1.5f, 0, 0 });

  std::optional<collisions::OverlapWitness> witness;
  EXPECT_TRUE(collisions::intersects(*first, *second, witness));
  EXPECT_FALSE(witness.has_value());
}

// The manifold reads a box's world frame from a cache; resizing the box alone, with no transform change,
// has to refresh it.
TEST(NarrowPhase, ABoxManifoldFollowsTheBoxsOwnResize)
{
  const auto [groundObject, ground] = makeCollider<BoxCollider>({ 0, 0, 0 });
  const auto [boxObject, box] = makeCollider<BoxCollider>({ 0, 1.5f, 0 });

  const auto before = collisions::findContact(*ground, *box);
  ASSERT_TRUE(before.has_value());
  EXPECT_NEAR(before->point.y, 0.5f, tolerance);

  box->setScale({ 1.0f, 0.8f, 1.0f });

  const auto after = collisions::findContact(*ground, *box);
  ASSERT_TRUE(after.has_value());
  EXPECT_NEAR(after->depth(), 0.3f, tolerance);
  EXPECT_NEAR(after->point.y, 0.7f, tolerance);
}

// A hull's face normals are cached per world-vertex rebuild. After the hull turns, its contact has to match a
// hull that never cached anything at that pose.
TEST(NarrowPhase, AHullContactAfterATurnMatchesAFreshHull)
{
  const auto [groundObject, ground] = makeCollider<BoxCollider>({ 0, 0, 0 }, { 5, 1, 5 });
  const auto [hullObject, hull] = makeCollider<ConvexMeshCollider>({ 0, 1.8f, 0 });

  ASSERT_TRUE(collisions::findContact(*hull, *ground).has_value());

  const auto transform = hullObject->getComponent<Transform>(ComponentType::transform);
  transform->setPosition({ 0, 2.0f, 0 });
  transform->setRotation({ 0, 0, 30 });

  const auto [freshObject, fresh] = makeCollider<ConvexMeshCollider>({ 0, 2.0f, 0 });
  freshObject->getComponent<Transform>(ComponentType::transform)->setRotation({ 0, 0, 30 });

  const auto turned = collisions::findContact(*hull, *ground);
  const auto expected = collisions::findContact(*fresh, *ground);
  ASSERT_TRUE(turned.has_value());
  ASSERT_TRUE(expected.has_value());

  EXPECT_EQ(turned->minimumTranslationVector, expected->minimumTranslationVector);
  EXPECT_EQ(turned->point, expected->point);
  ASSERT_EQ(turned->pointCount, expected->pointCount);
  for (std::uint8_t i = 0; i < expected->pointCount; ++i)
  {
    EXPECT_EQ(turned->points[i], expected->points[i]);
  }
}

// The box support picks a corner from the signs of the axis dots. Any corner of a tied face is as far as
// another, so what has to hold is that no corner lies further along the direction than the one picked.
TEST(NarrowPhase, BoxSupportPicksAFurthestCorner)
{
  const auto [object, box] = makeCollider<BoxCollider>({ 3.7f, -1.2f, 0.4f }, { 1.3f, 0.7f, 2.9f });
  object->getComponent<Transform>(ComponentType::transform)->setRotation({ 23.0f, 71.0f, -38.0f });
  const auto [alignedObject, aligned] = makeCollider<BoxCollider>({ 1.0f, 2.0f, 3.0f });

  std::vector<glm::vec3> directions = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 },
                                        { 0, 0, -1 } };
  for (int i = 0; i < 2000; ++i)
  {
    const float a = static_cast<float>(i) * 0.731f;
    const float b = static_cast<float>(i) * 1.913f;
    directions.emplace_back(std::cos(a) * std::sin(b), std::cos(b), std::sin(a) * std::sin(b));
  }

  for (const auto* collider : { box.get(), aligned.get() })
  {
    const auto& support = const_cast<BoxCollider*>(collider)->getWorldSupport();
    for (const auto& direction : directions)
    {
      const auto picked = support.furthestPoint(direction);
      EXPECT_TRUE(std::ranges::find(support.vertices, picked) != support.vertices.end());

      float furthest = std::numeric_limits<float>::lowest();
      for (const auto& vertex : support.vertices)
      {
        furthest = std::max(furthest, glm::dot(vertex, direction));
      }
      EXPECT_NEAR(glm::dot(picked, direction), furthest, 1e-5f * std::max(1.0f, std::fabs(furthest)));
    }
  }
}

TEST(NarrowPhase, TimeOfImpactIsTheShareOfTheSweepBeforeTheShapesTouch)
{
  const auto [object, box] = makeCollider<BoxCollider>({ -5, 0, 0 });
  const auto [wallObject, wall] = makeCollider<BoxCollider>({ 0, 0, 0 }, { 0.1f, 20, 20 });

  // The box's face is 3.9 short of the wall's, and the sweep takes it well out the far side.
  const auto through = collisions::timeOfImpact(*box, *wall, { 10, 0, 0 });
  ASSERT_TRUE(through.has_value());
  EXPECT_NEAR(*through, 0.39f, tolerance);

  EXPECT_FALSE(collisions::timeOfImpact(*box, *wall, { 3, 0, 0 }).has_value());
  EXPECT_FALSE(collisions::timeOfImpact(*box, *wall, { -10, 0, 0 }).has_value());

  moveTo(object, { -1, 0, 0 });
  const auto overlapping = collisions::timeOfImpact(*box, *wall, { 10, 0, 0 });
  ASSERT_TRUE(overlapping.has_value());
  EXPECT_FLOAT_EQ(*overlapping, 0.0f);
}

TEST(NarrowPhase, ASweepThroughATurnedWallStopsOnTheSideItCameFrom)
{
  const auto [object, sphere] = makeCollider<SphereCollider>({ -3, 0, 0 });
  const auto [wallObject, wall] = makeCollider<BoxCollider>({ 0, 0, 0 }, { 0.1f, 500, 500 });
  wallObject->getComponent<Transform>(ComponentType::transform)->setRotation({ 0, 30, 0 });
  const auto normal = wallObject->getComponent<Transform>(ComponentType::transform)->getOrientation() *
                      glm::vec3(1, 0, 0);
  const glm::vec3 sweep(20, 0, 0);

  const auto contact = collisions::findContact(*sphere, *wall, sweep);

  ASSERT_TRUE(contact.has_value());
  expectNear("normal", contact->normal(), -normal);
  // The distance left along the normal: the center's from the wall's middle, less the radius and half the thickness.
  EXPECT_NEAR(contact->overlap(), -(3.0f * normal.x - 1.0f - 0.1f), 0.02f);
}

TEST(NarrowPhase, ASweepThroughAWallNearItsEdgeIsNotReportedAsAnOverlap)
{
  // The shortest way out of this sweep is 1.5 up over the wall's edge, across the sweep.
  const auto [object, sphere] = makeCollider<SphereCollider>({ -3, 1.5f, 0 });
  const auto [wallObject, wall] = makeCollider<BoxCollider>({ 0, 0, 0 }, { 0.1f, 2, 20 });

  const auto contact = collisions::findContact(*sphere, *wall, { 20, 0, 0 });

  ASSERT_TRUE(contact.has_value());
  expectNear("normal", contact->normal(), { -1, 0, 0 });
  EXPECT_NEAR(contact->overlap(), -1.9f, 0.02f);
}

