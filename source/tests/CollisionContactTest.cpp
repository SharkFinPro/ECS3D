#include <gtest/gtest.h>

#include "CollisionSystem.h"
#include "collisions/TerrainContact.h"
#include "PhysicsSystem.h"
#include "PhysicsTestHelpers.h"
#include "TerrainRestingFixtures.h"
#include "TestPrinters.h"
#include "TestScene.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/RigidBody.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/BoxCollider.h"
#include "objects/components/collisions/SphereCollider.h"
#include "objects/components/collisions/Terrain.h"
#include "terrain/TerrainVolume.h"

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <cmath>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace {
  using fixtures::expectNear;

  // The server's tick.
  constexpr float tickLength = 1.0f / 50.0f;
  constexpr float unitsPerMeter = PhysicsSystem::unitsPerMeter;
  constexpr float gravity = 9.81f;

  struct World {
    fixtures::Scene scene = fixtures::makeScene();
    CollisionSystem collisions;

    // Top at y = 0 unless rotated.
    std::shared_ptr<Object> floor(const float degrees = 0.0f)
    {
      auto object = fixtures::addObject(scene, "Floor", { 0, -1, 0 }, { 20, 1, 20 });
      fixtures::addBoxCollider(object);
      fixtures::transformOf(object)->setRotation({ 0, 0, degrees });

      return object;
    }

    std::shared_ptr<Object> body(const glm::vec3& position, const bool sphere, const float mass = 10.0f,
                                 const bool falls = true)
    {
      auto object = fixtures::addObject(scene, "Body", position);
      if (sphere)
      {
        fixtures::addSphereCollider(object, 1.0f);
      }
      else
      {
        fixtures::addBoxCollider(object);
      }

      auto rigidBody = fixtures::addRigidBody(object);
      rigidBody->setMass(mass);
      rigidBody->setDoGravity(falls);
      rigidBody->setFriction(1.0f);

      return object;
    }

    void tick()
    {
      PhysicsSystem::fixedUpdate(*scene.objectManager, tickLength);
      collisions.fixedUpdate(*scene.objectManager, tickLength);
    }

    void run(const int ticks)
    {
      for (int i = 0; i < ticks; ++i)
      {
        tick();
      }
    }

    // This tick's pair of the two, entering or staying.
    [[nodiscard]] std::optional<CollisionPair> pairOf(const std::shared_ptr<Object>& a,
                                                      const std::shared_ptr<Object>& b) const
    {
      const auto wanted = CollisionPair::make(a->getUUID(), b->getUUID());
      for (const auto* list : { &collisions.getCollisionEnters(), &collisions.getCollisionStays() })
      {
        if (const auto found = std::ranges::find(*list, wanted); found != list->end())
        {
          return *found;
        }
      }

      return std::nullopt;
    }

    // The contact as object sees it.
    [[nodiscard]] std::optional<CollisionContact> contactOn(const std::shared_ptr<Object>& object,
                                                            const std::shared_ptr<Object>& other) const
    {
      const auto pair = pairOf(object, other);
      if (!pair)
      {
        return std::nullopt;
      }

      auto contact = collisions.contactOf(*pair);
      if (contact && pair->a != object->getUUID())
      {
        contact->normal = -contact->normal;
        contact->impulse = -contact->impulse;
      }

      return contact;
    }
  };

  std::shared_ptr<RigidBody> bodyOf(const std::shared_ptr<Object>& object)
  {
    return object->getComponent<RigidBody>(ComponentType::rigidBody);
  }

  // The impulse is the weight over one tick, straight up, within 5%.
  void expectCarries(const CollisionContact& contact, const float mass, const char* what)
  {
    const float weight = mass * gravity * tickLength;
    std::cout << "[weight] " << what << ": " << contact.impulse.x << " " << contact.impulse.y << " "
              << contact.impulse.z << " of " << weight << ", speed " << contact.relativeSpeed << std::endl;
    EXPECT_LT(glm::length(contact.impulse - glm::vec3(0, weight, 0)), 0.05f * weight) << what;
  }
}

TEST(CollisionContact, ARestingBodyReportsItsWeightAwakeAndAsleep)
{
  struct Case {
    const char* name;
    bool sphere;
    float degrees;
  };

  for (const auto& testCase : { Case{ "box", false, 0.0f }, Case{ "sphere", true, 0.0f },
                                Case{ "slope", false, 20.0f } })
  {
    for (const float mass : { 2.0f, 50.0f })
    {
      World world;
      const auto floor = world.floor(testCase.degrees);
      const float angle = glm::radians(testCase.degrees);
      // Just above the face, along its normal.
      const auto body = world.body(glm::vec3(0, -1, 0) + glm::vec3(-std::sin(angle), std::cos(angle), 0) * 2.01f,
                                   testCase.sphere, mass);
      fixtures::transformOf(body)->setRotation({ 0, 0, testCase.degrees });

      world.run(20);
      ASSERT_FALSE(bodyOf(body)->isAsleep()) << testCase.name;
      // A ball has nothing to hold it on a slope, so only the flat cases and the box carry.
      const auto awake = world.contactOn(body, floor);
      ASSERT_TRUE(awake) << testCase.name;
      expectCarries(*awake, mass, testCase.name);
      EXPECT_NEAR(awake->relativeSpeed, gravity * tickLength, 0.05f) << testCase.name;
      expectNear(awake->normal, glm::vec3(-std::sin(angle), std::cos(angle), 0), 1e-3f);

      world.run(100);
      ASSERT_TRUE(bodyOf(body)->isAsleep()) << testCase.name;
      const auto asleep = world.contactOn(body, floor);
      ASSERT_TRUE(asleep) << testCase.name;
      expectCarries(*asleep, mass, testCase.name);
      EXPECT_EQ(asleep->relativeSpeed, 0.0f) << testCase.name;
    }
  }
}

TEST(CollisionContact, TheBottomOfAStackCarriesBothBoxes)
{
  World world;
  const auto floor = world.floor();
  const auto bottom = world.body({ 0, 1.01f, 0 }, false);
  const auto top = world.body({ 0, 3.02f, 0 }, false);
  world.run(20);

  const auto contact = world.contactOn(bottom, floor);
  ASSERT_TRUE(contact);
  expectCarries(*contact, 20.0f, "stack");
  ASSERT_TRUE(world.contactOn(top, bottom));
}

TEST(CollisionContact, IsTheMirrorImageFromTheOtherSideOfThePair)
{
  World world;
  const auto floor = world.floor();
  const auto box = world.body({ 0, 1.01f, 0 }, false);
  world.run(20);

  const auto pair = world.pairOf(box, floor);
  ASSERT_TRUE(pair);
  const CollisionPair swapped{ pair->b, pair->a, pair->colliderB, pair->colliderA };

  const auto one = world.collisions.contactOf(*pair);
  const auto other = world.collisions.contactOf(swapped);
  ASSERT_TRUE(one && other);
  expectNear(one->normal, pair->a == box->getUUID() ? glm::vec3(0, 1, 0) : glm::vec3(0, -1, 0), 1e-4f);
  expectNear(other->normal, -one->normal, 1e-4f);
  expectNear(other->impulse, -one->impulse, 1e-4f);
  expectNear(other->point, one->point, 1e-4f);
  EXPECT_EQ(other->points.size(), one->points.size());
}

// A box falling onto the floor with nothing but its own speed. Ticks until the tick that slows it short of the floor.
namespace {
  constexpr float fallSpeed = 4.0f;
  constexpr float fallMass = 3.0f;

  std::shared_ptr<Object> fallToApproach(World& world)
  {
    const auto box = world.body({ 0, 2.5f, 0 }, false, fallMass, false);
    const float start = -fallSpeed * unitsPerMeter * tickLength;
    bodyOf(box)->setVelocity({ 0, start, 0 });

    for (int i = 0; i < 10 && bodyOf(box)->getVelocity().y == start; ++i)
    {
      world.tick();
    }

    return box;
  }
}

TEST(CollisionContact, AFallEntersOnceStoppedWithTheWholeHit)
{
  World world;
  const auto floor = world.floor();
  const auto box = fallToApproach(world);
  ASSERT_LT(bodyOf(box)->getVelocity().y, 0.0f) << "partly stopped";
  EXPECT_TRUE(world.collisions.getCollisionEnters().empty());

  world.tick();
  ASSERT_EQ(world.collisions.getCollisionEnters().size(), 1u);
  EXPECT_NEAR(bodyOf(box)->getVelocity().y, 0.0f, 1e-3f);
  const auto hit = world.contactOn(box, floor);
  ASSERT_TRUE(hit);
  std::cout << "[speed] " << hit->relativeSpeed << ", enter impulse " << hit->impulse.y << std::endl;
  EXPECT_NEAR(hit->relativeSpeed, fallSpeed, 0.01f);
  expectNear(hit->impulse, { 0, fallMass * fallSpeed, 0 }, 0.05f * fallMass * fallSpeed);

  world.tick();
  EXPECT_TRUE(world.collisions.getCollisionEnters().empty());
  const auto rest = world.contactOn(box, floor);
  ASSERT_TRUE(rest);
  EXPECT_NEAR(rest->impulse.y, 0.0f, 0.05f);
  EXPECT_NEAR(rest->relativeSpeed, 0.0f, 0.05f);
}

TEST(CollisionContact, AnApproachThatNeverTouchesIsForgotten)
{
  World world;
  const auto floor = world.floor();
  const auto box = fallToApproach(world);
  ASSERT_TRUE(world.collisions.getCollisionEnters().empty());

  bodyOf(box)->setVelocity({ 0, 0, 0 });
  fixtures::transformOf(box)->setPosition({ 0, 10.0f, 0 });
  world.tick();

  fixtures::transformOf(box)->setPosition({ 0, 0.99f, 0 });
  world.tick();
  const auto contact = world.contactOn(box, floor);
  ASSERT_TRUE(contact);
  EXPECT_NEAR(contact->relativeSpeed, 0.0f, 0.05f);
  EXPECT_LT(glm::length(contact->impulse), 0.5f);
}

TEST(CollisionContact, ARiderOnASinkingPlatformDoesNotAddItsWeightUp)
{
  World world;
  const auto platform = world.floor();
  const auto box = world.body({ 0, 0.99f, 0 }, false);
  world.run(20);

  int apart = 0;
  for (int i = 0; i < 100; ++i)
  {
    fixtures::transformOf(platform)->setPosition(fixtures::positionOf(platform) - glm::vec3(0, 0.05f, 0));
    world.tick();
    apart += world.pairOf(box, platform) ? 0 : 1;
  }
  ASSERT_GT(apart, 80);
  ASSERT_FALSE(world.pairOf(box, platform));

  for (int i = 0; i < 10 && world.collisions.getCollisionEnters().empty(); ++i)
  {
    world.tick();
  }

  const auto contact = world.contactOn(box, platform);
  ASSERT_TRUE(contact);
  const float weight = 10.0f * gravity * tickLength;
  std::cout << "[platform] apart " << apart << " ticks, enter impulse " << contact->impulse.y << " of " << weight
            << " a tick, speed " << contact->relativeSpeed << std::endl;
  // The fall the rider is stopped from, at the platform's 0.5 m/s, and no more than two ticks of weight.
  EXPECT_LT(contact->impulse.y, 10.0f * 0.5f + 2.2f * weight);
  EXPECT_LT(contact->relativeSpeed, 1.0f);
}

TEST(CollisionContact, AnExitHasNoCollidersAndNoContact)
{
  World world;
  const auto floor = world.floor();
  const auto box = world.body({ 0, 0.99f, 0 }, false, 10.0f, false);
  world.tick();
  ASSERT_TRUE(world.contactOn(box, floor));

  // About to land again from short of the floor: the pair has a contact cached, and has exited.
  fixtures::transformOf(box)->setPosition({ 0, 2.0f, 0 });
  bodyOf(box)->setVelocity({ 0, -1.5f, 0 });
  world.tick();

  ASSERT_EQ(world.collisions.getCollisionExits().size(), 1u);
  ASSERT_FALSE(world.collisions.getContactCache().empty());
  const auto& exit = world.collisions.getCollisionExits().front();
  EXPECT_EQ(exit.colliderA, nullptr);
  EXPECT_EQ(exit.colliderB, nullptr);
  EXPECT_FALSE(world.collisions.contactOf(exit));
}

TEST(CollisionContact, BallsThatBounceApartStillEnterWithTheChangeInMomentum)
{
  constexpr float firstMass = 2.0f;

  World world;
  const auto first = world.body({ 0, 0, 0 }, true, firstMass, false);
  const auto second = world.body({ 3.0f, 0, 0 }, true, 3.0f, false);
  bodyOf(first)->setVelocity({ 0.4f, 0, 0 });
  bodyOf(second)->setVelocity({ -0.4f, 0, 0 });

  for (int i = 0; i < 10 && world.collisions.getCollisionEnters().empty(); ++i)
  {
    world.tick();
  }

  ASSERT_EQ(world.collisions.getCollisionEnters().size(), 1u);
  const float after = bodyOf(first)->getVelocity().x;
  ASSERT_LT(after, 0.0f) << "they bounced";
  const auto contact = world.contactOn(first, second);
  ASSERT_TRUE(contact);
  const float momentum = firstMass * (after - 0.4f) / (unitsPerMeter * tickLength);
  expectNear(contact->impulse, { momentum, 0, 0 }, 1e-3f);
  EXPECT_NEAR(contact->relativeSpeed, 0.8f / (unitsPerMeter * tickLength), 0.01f);

  world.tick();
  EXPECT_EQ(world.collisions.getCollisionExits().size(), 1u);
}

TEST(CollisionContact, APairClosingOnItsOwnButNotOnEachOtherRaisesNothing)
{
  World world;
  const auto chaser = world.body({ 0, 0, 0 }, true, 1.0f, false);
  const auto runner = world.body({ 2.2f, 0, 0 }, true, 1.0f, false);
  bodyOf(chaser)->setVelocity({ 0.4f, 0, 0 });
  bodyOf(runner)->setVelocity({ 0.4f, 0, 0 });

  world.run(3);
  EXPECT_TRUE(world.collisions.getCollisionEnters().empty());
  EXPECT_TRUE(world.collisions.getCollisionStays().empty());

  bodyOf(runner)->setVelocity({ 0, 0, 0 });
  world.tick();
  EXPECT_EQ(world.collisions.getCollisionEnters().size(), 1u);
}

// Only a bounce is reported short of meeting, and its points belong between the two bodies.
TEST(CollisionContact, ABounceSolvedShortOfMeetingReportsPointsBetweenTheBodies)
{
  for (const std::string name : { "box", "sphere" })
  {
    World world;
    const bool sphere = name == "sphere";
    const auto target = world.body({ 0, 0, 0 }, sphere, 10.0f, false);
    const auto mover = world.body({ 0, 5.5f, 0 }, sphere, 10.0f, false);
    // Two units a tick, so the hit is solved with well over half a unit still to go.
    bodyOf(mover)->setVelocity({ 0, -2.0f, 0 });

    for (int i = 0; i < 10 && world.collisions.getCollisionEnters().empty(); ++i)
    {
      world.tick();
    }

    const float below = fixtures::positionOf(target).y + 1.0f;
    const float gap = fixtures::positionOf(mover).y - 1.0f - below;
    const auto contact = world.contactOn(mover, target);
    ASSERT_TRUE(contact) << name;
    const float between = contact->point.y - below;
    float worst = 0.0f;
    for (const auto& point : contact->points)
    {
      worst = std::max(worst, std::abs(point.y - contact->point.y));
    }

    std::cout << "[points] " << name << ": gap " << gap << ", point " << between << " above the target, spread "
              << worst << std::endl;
    EXPECT_LT(worst, 0.1f) << name;
    ASSERT_GT(gap, 0.5f) << name;
    EXPECT_NEAR(between, gap * 0.5f, 0.1f) << name;
  }
}

// A box sliding along the floor into a wall of the same terrain: the floor manifold overlaps as the wall's is still
// short, and the two normals are square to each other.
TEST(CollisionContact, EachManifoldsPointsMoveAlongItsOwnNormal)
{
  constexpr float wall = terrainResting::center;

  terrainResting::World world([](const glm::vec3 p) { return std::min(p.y, wall - p.x); });
  const auto box = terrainResting::addBody(world, terrainResting::Shape::box, { wall - 2.0f, 0.99f, 48.0f },
                                           { 0, 0, 0 }, 0.0f);
  box.body->setVelocity({ 2.0f, 0, 0 });
  world.tickOnce();

  ASSERT_EQ(world.collisions.getCollisionEnters().size(), 1u);
  const auto pair = world.collisions.getCollisionEnters().front();
  const auto contact = world.collisions.contactOf(pair);
  ASSERT_TRUE(contact);

  size_t reported = 0;
  float farthestMoved = 0.0f;
  const auto& cache = world.collisions.getContactCache();
  for (uint32_t subIndex = 0; subIndex < collisions::maxTerrainManifolds; ++subIndex)
  {
    const auto found = cache.find(ContactSolver::keyOf(pair.colliderA, pair.colliderB, subIndex));
    for (size_t i = 0; found != cache.end() && i < found->second.pointCount; ++i)
    {
      const auto moved = contact->points.at(reported++) - found->second.points[i].position;
      EXPECT_LT(glm::length(glm::cross(moved, found->second.normal)), 1e-3f) << subIndex;
      farthestMoved = std::max(farthestMoved, glm::length(moved));
    }
  }

  std::cout << "[wall] " << reported << " points, farthest moved " << farthestMoved << std::endl;
  EXPECT_GT(farthestMoved, 0.3f) << "the wall's points start short of it";
  for (const auto& point : contact->points)
  {
    EXPECT_LT(std::abs(std::min(point.y, wall - point.x)), 0.1f);
  }
}

// Each wall of a valley is a manifold of its own, cached under its own sub-index.
TEST(CollisionContact, ATerrainContactSumsEveryManifold)
{
  constexpr float mass = 10.0f;

  terrainResting::World world(terrainResting::valleyGround());
  const auto box = terrainResting::addBody(world, terrainResting::Shape::box, { terrainResting::center, 2.05f, 48.0f },
                                           { 0, 0, 0 }, 1.0f);
  box.body->setMass(mass);
  world.run(100);

  const auto& stays = world.collisions.getCollisionStays();
  ASSERT_EQ(stays.size(), 1u);
  const auto pair = stays.front();

  size_t manifolds = 0;
  size_t cachedPoints = 0;
  const auto& cache = world.collisions.getContactCache();
  for (uint32_t subIndex = 0; subIndex < collisions::maxTerrainManifolds; ++subIndex)
  {
    const auto found = cache.find(ContactSolver::keyOf(pair.colliderA, pair.colliderB, subIndex));
    if (found != cache.end())
    {
      ++manifolds;
      cachedPoints += found->second.pointCount;
    }
  }
  ASSERT_GT(manifolds, 1u);

  auto contact = world.collisions.contactOf(pair);
  ASSERT_TRUE(contact);
  if (pair.a != box.object->getUUID())
  {
    contact->impulse = -contact->impulse;
  }

  EXPECT_EQ(contact->points.size(), cachedPoints);
  const auto onLeftWall = [](const glm::vec3& point) { return point.x < terrainResting::center; };
  EXPECT_TRUE(std::ranges::any_of(contact->points, onLeftWall));
  EXPECT_FALSE(std::ranges::all_of(contact->points, onLeftWall));

  std::cout << "[manifolds] " << manifolds << ", points " << contact->points.size() << ", impulse "
            << contact->impulse.x << " " << contact->impulse.y << " " << contact->impulse.z << " of "
            << mass * gravity * tickLength << std::endl;
  EXPECT_NEAR(contact->impulse.y, mass * gravity * tickLength, 0.05f * mass * gravity * tickLength);
}

TEST(CollisionContact, ATriggerPairHasNoContactAndTurningOneIntoItExitsAndEnters)
{
  World world;
  const auto floor = world.floor();
  const auto box = world.body({ 0, 1.01f, 0 }, false);
  world.run(5);
  ASSERT_TRUE(world.contactOn(box, floor));

  for (const bool trigger : { true, false })
  {
    floor->getComponent<Collider>(ComponentType::collider)->setIsTrigger(trigger);
    bodyOf(box)->setDoGravity(!trigger);
    bodyOf(box)->setVelocity({ 0, 0, 0 });
    world.tick();

    const auto& enters = world.collisions.getCollisionEnters();
    const auto& exits = world.collisions.getCollisionExits();
    ASSERT_EQ(enters.size(), 1u) << trigger;
    ASSERT_EQ(exits.size(), 1u) << trigger;
    EXPECT_TRUE(world.collisions.getCollisionStays().empty()) << trigger;
    EXPECT_EQ(enters.front().trigger, trigger);
    EXPECT_EQ(exits.front().trigger, !trigger);
    EXPECT_EQ(world.collisions.contactOf(enters.front()).has_value(), !trigger);
  }
}
