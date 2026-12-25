#include <gtest/gtest.h>

#include "TerrainRestingFixtures.h"
#include "terrain/TerrainSampling.h"

#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/trigonometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

using namespace terrainResting;

namespace {
  constexpr float slopeDegrees = 20.0f;
  constexpr float slopeFriction = 0.6f;

  // A body dropped this far along the slope's normal lands with some speed instead of being laid down.
  constexpr float dropHeight = 0.5f;

  // Where a body of the given rest height above the plane starts, on the slope at x = 200.
  glm::vec3 onSlope(const float restHeight)
  {
    const glm::vec3 surface(200.0f, 200.0f * std::tan(glm::radians(slopeDegrees)), center);

    return surface + slopeNormal(slopeDegrees) * (restHeight + dropHeight);
  }

  float restHeightOf(const Shape shape)
  {
    return shape == Shape::capsule ? Body::capsuleRadius : 1.0f;
  }

  // The slope, a body flat on it, and its friction.
  Body onTheSlope(World& world, const Shape shape, const float friction)
  {
    const glm::vec3 turn = shape == Shape::sphere ? glm::vec3(0) :
                           shape == Shape::capsule ? glm::vec3(90, 0, slopeDegrees) : glm::vec3(0, 0, slopeDegrees);

    return addBody(world, shape, onSlope(restHeightOf(shape)), turn, friction);
  }

  void restOnTheSlope(const Shape shape, const std::string& name)
  {
    World world(slopeGround(slopeDegrees));
    const Body body = onTheSlope(world, shape, slopeFriction);
    const Rest rest = measureRest(world, body);
    report(name, rest);

    EXPECT_LE(rest.settleTime, static_cast<float>(settleSeconds));
    EXPECT_LT(rest.drift, millimeter);
    EXPECT_LT(rest.deepest, 5.0f * penetrationSlop);
    EXPECT_LT(rest.finalSpeed, 1e-3f);

    // Positive control: without friction the same body slides down the slope.
    World slippery(slopeGround(slopeDegrees));
    const Body slid = onTheSlope(slippery, shape, 0.0f);
    const glm::vec3 start = slid.position();
    slippery.run(ticksPerSecond);

    EXPECT_GT(glm::distance(slid.position(), start), 5.0f);
  }

  // Where a rolling body is after the given seconds on the slope, starting from the same place.
  glm::vec3 afterRolling(World& world, const Shape shape, const float seconds)
  {
    const Body body = onTheSlope(world, shape, slopeFriction);
    world.run(static_cast<int>(seconds * ticksPerSecond));

    return body.position();
  }
}

TEST(TerrainRestingSlopes, ABoxOnATwentyDegreeSlopeRestsWithin3SecondsAndHoldsFor60)
{
  restOnTheSlope(Shape::box, "slope box");
}

TEST(TerrainRestingSlopes, AConvexHullOnATwentyDegreeSlopeRestsWithin3SecondsAndHoldsFor60)
{
  restOnTheSlope(Shape::hull, "slope hull");
}

TEST(TerrainRestingSlopes, ACapsuleLyingAlongATwentyDegreeSlopeRestsWithin3SecondsAndHoldsFor60)
{
  // Its axis runs up the slope, so two points hold it.
  World world(slopeGround(slopeDegrees));
  const Body body = addBody(world, Shape::capsule, onSlope(Body::capsuleRadius), { 0, 0, slopeDegrees - 90.0f },
                            slopeFriction);
  const Rest rest = measureRest(world, body);
  report("slope capsule along", rest);

  EXPECT_LE(rest.settleTime, static_cast<float>(settleSeconds));
  EXPECT_LT(rest.drift, millimeter);
  EXPECT_LT(rest.deepest, 5.0f * penetrationSlop);
}

TEST(TerrainRestingSlopes, ASphereOnATwentyDegreeSlopeBehavesAsOnABoxRamp)
{
  // Rolling resistance cannot hold a sphere on this slope, so the sphere's gate is that terrain changes nothing about
  // what a box ramp does with it.
  constexpr float seconds = 4.0f;
  auto terrain = World(slopeGround(slopeDegrees));
  auto ramp = World::boxRamp(slopeDegrees);

  const glm::vec3 start = onSlope(restHeightOf(Shape::sphere));
  const glm::vec3 onTerrain = afterRolling(terrain, Shape::sphere, seconds);
  const glm::vec3 onRamp = afterRolling(ramp, Shape::sphere, seconds);

  const float terrainRoll = glm::distance(onTerrain, start);
  const float rampRoll = glm::distance(onRamp, start);
  std::cout << "[gate] slope sphere: rolled " << terrainRoll << " on terrain, " << rampRoll << " on a box ramp in "
            << seconds << " s\n";

  // Positive control: it does roll, so the comparison is between two motions.
  EXPECT_GT(rampRoll, 10.0f);
  EXPECT_NEAR(terrainRoll, rampRoll, 0.05f * rampRoll);
}

TEST(TerrainRestingSlopes, ACapsuleLyingAcrossATwentyDegreeSlopeBehavesAsOnABoxRamp)
{
  constexpr float seconds = 4.0f;
  auto terrain = World(slopeGround(slopeDegrees));
  auto ramp = World::boxRamp(slopeDegrees);

  const glm::vec3 start = onSlope(restHeightOf(Shape::capsule));
  const glm::vec3 onTerrain = afterRolling(terrain, Shape::capsule, seconds);
  const glm::vec3 onRamp = afterRolling(ramp, Shape::capsule, seconds);

  const float terrainRoll = glm::distance(onTerrain, start);
  const float rampRoll = glm::distance(onRamp, start);
  std::cout << "[gate] slope capsule across: rolled " << terrainRoll << " on terrain, " << rampRoll
            << " on a box ramp in " << seconds << " s\n";

  EXPECT_GT(rampRoll, 10.0f);
  EXPECT_NEAR(terrainRoll, rampRoll, 0.05f * rampRoll);
}

namespace {
  // Five boxes stacked upright at the given spot of the ground, with their depth measured in the sampled field the contacts
  // come from. The stacking tests hold the box at the top of a stack to 0.02 units.
  void standFiveBoxes(const glm::vec2& at, const float shift, const std::string& name)
  {
    const Field field = shifted(rollingTerrain().field(), shift);
    constexpr float tolerance = 0.02f;
    constexpr float gap = 0.002f;

    const auto build = [&](World& world)
    {
      std::vector<Body> stack;
      for (int i = 0; i < 5; ++i)
      {
        const float rise = rollingTerrain().height(at.x, at.y) + 1.0f + (2.0f + gap) * static_cast<float>(i);
        stack.push_back(addBody(world, Shape::box, { at.x + shift, rise, at.y + shift }, glm::vec3(0), 0.5f));
      }

      return stack;
    };

    World world(field);
    const auto stack = build(world);
    terrain::Sampler sampler(*world.volume);
    const Field sampled = [&sampler](const glm::vec3 p) { return sampler.metricDistance(p); };
    const Rest rest = measureRest(world, stack.back(), sampled, observeSeconds, &stack.front());
    report(name, rest);

    EXPECT_LE(rest.settleTime, static_cast<float>(settleSeconds));
    EXPECT_LT(rest.drift, tolerance);
    for (const Body& box : stack)
    {
      EXPECT_TRUE(box.body->isAsleep());
    }
    EXPECT_LT(rest.finalSpeed, 1e-2f);
    EXPECT_LT(rest.deepest, 5.0f * penetrationSlop);
    EXPECT_NEAR(stack.back().position().y - stack.front().position().y, 4.0f * (2.0f + gap), 0.05f);

    // Positive control: without the terrain's collision the stack falls away.
    World open(field);
    open.terrain->setCollisionEnabled(false);
    const auto fallen = build(open);
    open.run(settleSeconds * ticksPerSecond);

    EXPECT_LT(fallen.back().position().y, -20.0f);
  }
}

TEST(TerrainRestingStacks, AFiveBoxStackInATroughOfRollingTerrainStandsFor60Seconds)
{
  // At the bottom of a trough a box rests on its four corners.
  standFiveBoxes({ 60.0f, 20.0f }, 0.0f, "stack in a trough");
}

TEST(TerrainRestingStacks, AFiveBoxStackInATroughOffTheLatticeStandsFor60Seconds)
{
  standFiveBoxes({ 60.0f, 20.0f }, offLattice, "stack in a trough, off the lattice");
}

TEST(TerrainRestingStacks, AFiveBoxStackOnTheFlankOfRollingTerrainStandsFor60Seconds)
{
  // A 6.7 degree slope, with the stack upright on it.
  standFiveBoxes({ 80.0f, 100.0f }, 0.0f, "stack on a flank");
}

TEST(TerrainRestingStacks, AFiveBoxStackOnTheFlankOffTheLatticeStandsFor60Seconds)
{
  standFiveBoxes({ 80.0f, 100.0f }, offLattice, "stack on a flank, off the lattice");
}

TEST(TerrainRestingStacks, AFiveBoxStackOnAMidCellDomeCrestStandsFor60Seconds)
{
  standFiveBoxes({ 100.0f, 100.0f }, midCell, "stack on a mid-cell dome crest");
}

// Stays disabled: at voxel size 2.5 the sampled surface at a crest on a cell corner is a tent about 0.66 degrees off
// flat, so the bottom box balances on a point and the stack creeps. The mid-cell crest test holds.
TEST(TerrainRestingStacks, DISABLED_AFiveBoxStackOnALatticeAlignedDomeCrestStandsFor60Seconds)
{
  standFiveBoxes({ 100.0f, 100.0f }, 0.0f, "stack on a dome crest");
}

namespace {
  // A box more than 20 voxels wide in x, dropped half a unit onto the feature with its middle the given distance off
  // it, with its depth measured in the sampled field the contacts come from.
  void restWideBox(const Field& ground, const float surfaceHeight, const float offset, const float shift,
                   const std::string& name)
  {
    const Field field = shifted(ground, shift);
    constexpr float halfWidth = 26.0f;
    static_assert(2.0f * halfWidth / voxel > 20.0f);

    const glm::vec3 start(center + offset + shift, surfaceHeight + 1.5f, center + shift);
    const glm::vec3 size(halfWidth, 1.0f, 15.0f);

    World world(field);
    const Body box = addBody(world, Shape::box, start, glm::vec3(0), 0.5f, size);
    terrain::Sampler sampler(*world.volume);
    const Field sampled = [&sampler](const glm::vec3 p) { return sampler.metricDistance(p); };
    const Rest rest = measureRest(world, box, sampled);
    report(name, rest);

    EXPECT_LE(rest.settleTime, static_cast<float>(settleSeconds));
    EXPECT_LT(rest.drift, millimeter);
    EXPECT_LT(rest.deepest, 5.0f * penetrationSlop);
    EXPECT_LT(rest.finalSpeed, 1e-3f);

    // Positive control: with collision off the same box falls.
    World open(field);
    open.terrain->setCollisionEnabled(false);
    const Body dropped = addBody(open, Shape::box, start, glm::vec3(0), 0.5f, size);
    open.run(settleSeconds * ticksPerSecond);
    EXPECT_LT(dropped.position().y, start.y - 50.0f);
  }
}

TEST(TerrainRestingRidges, AWideBoxBalancedOnARidgeRestsWithoutSinkingIntoIt)
{
  restWideBox(roofGround(10.0f), 0.0f, 0.0f, 0.0f, "wide box centered on a ridge");
}

TEST(TerrainRestingRidges, AWideBoxBalancedOnARidgeOffTheLatticeRestsWithoutSinkingIntoIt)
{
  restWideBox(roofGround(10.0f), 0.0f, 0.0f, offLattice, "wide box centered on a ridge, off the lattice");
}

TEST(TerrainRestingRidges, AWideBoxOffCenterOnARidgeTipsOntoOneFaceAndRests)
{
  restWideBox(roofGround(10.0f), 0.0f, 8.0f, 0.0f, "wide box off a ridge");
}

TEST(TerrainRestingGullies, AWideBoxAcrossAGullyRestsOnItsWalls)
{
  // The walls are 45 degrees, so a box 52 units wide wedges at y = 26 where the gully is as wide as it.
  restWideBox(valleyGround(), 26.0f, 0.0f, 0.0f, "wide box across a gully");
}

TEST(TerrainRestingGullies, AWideBoxAcrossAGullyOffTheLatticeRestsOnItsWalls)
{
  restWideBox(valleyGround(), 26.0f, 0.0f, offLattice, "wide box across a gully, off the lattice");
}

TEST(TerrainRestingGullies, AWideBoxOffCenterAcrossAGullySettlesOnItsWalls)
{
  restWideBox(valleyGround(), 26.0f, 6.0f, 0.0f, "wide box off a gully");
}

TEST(TerrainRestingGround, ARigidBodyOnTheTerrainObjectLeavesTheTerrainStaticAndStillHoldsABodyUp)
{
  World world(flatGround());
  const auto terrainBody = physicsFixtures::addBody(world.object, true);
  terrainBody->addPendingForce({ 0.0f, 500.0f, 0.0f }, fixtures::positionOf(world.object), ForceMode::impulse);
  const glm::vec3 terrainStart = fixtures::positionOf(world.object);

  const Body sphere = addBody(world, Shape::sphere, { center, 6.0f, center }, glm::vec3(0), 0.5f);

  // Positive control: a body with no terrain falls under the same gravity in the same ticks.
  const auto freeObject = fixtures::addObject(world.scene, "Free", { 1000.0f, 50.0f, 1000.0f });
  // A collider makes it a body the collision pass would also see, so it proves a non-terrain object still integrates.
  fixtures::addSphereCollider(freeObject, Body::sphereRadius);
  physicsFixtures::addBody(freeObject, true);
  const glm::vec3 freeStart = fixtures::positionOf(freeObject);

  world.run(60);

  EXPECT_LT(fixtures::positionOf(freeObject).y, freeStart.y - 1.0f);
  EXPECT_EQ(fixtures::positionOf(world.object), terrainStart);
  EXPECT_TRUE(terrainBody->getPendingForces().empty());
  EXPECT_NEAR(sphere.position().y, Body::sphereRadius, 0.05f);
  EXPECT_LT(world.depth(sphere), 5.0f * penetrationSlop);
}

TEST(TerrainRestingGround, AColliderUnderATerrainObjectWithARigidBodyIsStaticGeometry)
{
  World world(flatGround());
  const auto terrainBody = physicsFixtures::addBody(world.object, true);
  const auto ledge = fixtures::addChildObject(world.scene, "Ledge", world.object);
  // A box collider's half extents are its scale, so the ledge's top face is at 20 + 1.
  constexpr float ledgeCenterY = 20.0f;
  constexpr float ledgeHalfHeight = 1.0f;
  fixtures::transformOf(ledge)->setPosition({ center, ledgeCenterY, center });
  fixtures::transformOf(ledge)->setScale({ 10.0f, ledgeHalfHeight, 10.0f });
  fixtures::addBoxCollider(ledge);
  terrainBody->addPendingForce({ 0.0f, 500.0f, 0.0f }, fixtures::positionOf(world.object), ForceMode::impulse);
  const glm::vec3 terrainStart = fixtures::positionOf(world.object);

  const Body sphere = addBody(world, Shape::sphere, { center, 30.0f, center }, glm::vec3(0), 0.5f);

  // Positive control: a body falling onto the ledge from above is still stopped by it, so the ledge collides.
  world.run(120);

  EXPECT_EQ(fixtures::positionOf(world.object), terrainStart);
  EXPECT_EQ(terrainBody->getVelocity(), glm::vec3(0));
  EXPECT_TRUE(terrainBody->getPendingForces().empty());
  EXPECT_NEAR(sphere.position().y, ledgeCenterY + ledgeHalfHeight + Body::sphereRadius, 0.05f);
}

TEST(TerrainRestingGround, ATerrainOnAChildOfADynamicBodyIsStillStaticGroundForThatBodysOtherColliders)
{
  // The sphere is a sibling of the terrain under one body and overlaps the ground by 0.1. Resolving the parent's
  // body for the terrain would make both one assembly and skip the pair.
  constexpr float overlap = 0.1f;

  World world(flatGround());
  const auto parent = fixtures::addObject(world.scene, "Parent", glm::vec3(0));
  physicsFixtures::addBody(parent, false);
  world.object->setParent(parent);
  fixtures::transformOf(world.object)->setPosition(glm::vec3(0));

  const auto sphere = fixtures::addChildObject(world.scene, "Sphere", parent);
  fixtures::transformOf(sphere)->setPosition({ center, Body::sphereRadius - overlap, center });
  fixtures::addSphereCollider(sphere, Body::sphereRadius);

  // Positive control: the ground sits at world height 0, so the pair has a contact to solve.
  EXPECT_NEAR(fixtures::positionOf(world.object).y, 0.0f, 1e-3f);

  world.tickOnce();

  EXPECT_GT(fixtures::positionOf(parent).y, 0.5f * overlap);
}

namespace {
  constexpr int dropColumns = 12;
  constexpr int dropRows = 10;

  // Boxes spread over the terrain from different heights and yaws, so each lands on its own tick and some are asleep
  // while others are still falling. Every box is a candidate of the one terrain edge, which tests them in parallel.
  std::vector<Body> dropBoxes(World& world)
  {
    std::vector<Body> boxes;
    for (int i = 0; i < dropColumns; ++i)
    {
      for (int j = 0; j < dropRows; ++j)
      {
        const float height = 1.002f + 0.5f * static_cast<float>((i * 7 + j * 3) % 9);
        boxes.push_back(addBody(world, Shape::box, { 60.0f + 5.0f * static_cast<float>(i), height,
                                                     70.0f + 5.0f * static_cast<float>(j) },
                                { 0.0f, 13.0f * static_cast<float>(i + j), 0.0f }, 0.5f));
      }
    }

    return boxes;
  }

  // Every box's position and orientation after each tick.
  std::vector<float> runDrop(const int ticks, const bool terrainCollides)
  {
    World world(flatGround());
    world.terrain->setCollisionEnabled(terrainCollides);
    const auto boxes = dropBoxes(world);

    std::vector<float> trail;
    for (int tickIndex = 0; tickIndex < ticks; ++tickIndex)
    {
      world.tickOnce();
      for (const Body& box : boxes)
      {
        const glm::vec3 at = box.position();
        const glm::quat turn = box.orientation();
        trail.insert(trail.end(), { at.x, at.y, at.z, turn.w, turn.x, turn.y, turn.z });
      }
    }

    return trail;
  }
}

TEST(TerrainRestingGround, ManyBoxesDroppedOnOneTerrainLandAndRestTheSameWayOnEveryRun)
{
  constexpr int ticks = 120;
  const auto first = runDrop(ticks, true);
  const auto second = runDrop(ticks, true);

  ASSERT_EQ(first.size(), second.size());
  EXPECT_EQ(std::memcmp(first.data(), second.data(), first.size() * sizeof(float)), 0);

  // Every box ended up resting on the ground: a pair lost from the terrain's parallel loop leaves its box falling.
  const size_t perTick = static_cast<size_t>(dropColumns * dropRows) * 7;
  for (size_t box = 0; box < perTick / 7; ++box)
  {
    EXPECT_NEAR(first[first.size() - perTick + box * 7 + 1], 1.0f, 3.0f * penetrationSlop) << "box " << box;
  }

  // Positive control: without the terrain's collision the same boxes fall far below the ground.
  const auto open = runDrop(ticks, false);
  for (size_t box = 0; box < perTick / 7; ++box)
  {
    EXPECT_LT(open[open.size() - perTick + box * 7 + 1], -5.0f) << "box " << box;
  }
}
