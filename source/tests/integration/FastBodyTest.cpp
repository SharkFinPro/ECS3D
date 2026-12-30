#include <gtest/gtest.h>

#include "CollisionSystem.h"
#include "ConvexMeshFixtures.h"
#include "PhysicsSystem.h"
#include "PhysicsTestHelpers.h"
#include "TerrainRestingFixtures.h"
#include "TestScene.h"
#include "UnsweptMotion.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/HingeJoint.h"
#include "objects/components/RigidBody.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/BoxCollider.h"
#include "objects/components/collisions/CapsuleCollider.h"
#include "objects/components/collisions/ConvexMeshCollider.h"
#include "objects/components/collisions/CylinderCollider.h"
#include "objects/components/collisions/SphereCollider.h"
#include "objects/components/collisions/Terrain.h"
#include "terrain/TerrainVolume.h"

#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/trigonometric.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <memory>

namespace {
  using fixtures::addObject;
  using fixtures::positionOf;
  using fixtures::transformOf;
  using physicsFixtures::addBody;

  constexpr float tick = 1.0f / 50.0f;

  // The wall is two units thick about x = 0, so this is the face a body moving toward +x meets.
  constexpr float wallFace = -1.0f;
  constexpr float slop = 0.1f;

  enum class Shape { sphere, box, capsule };

  constexpr std::array<Shape, 3> shapes{ Shape::sphere, Shape::box, Shape::capsule };
  constexpr std::array<float, 8> distances{ 0.0f, 0.1f, 0.5f, 1.0f, 2.0f, 4.0f, 8.0f, 20.0f };
  constexpr std::array<float, 6> speeds{ 10.0f, 20.0f, 30.0f, 60.0f, 100.0f, 200.0f };

  // Meters per second as RigidBodyBindings stores it.
  glm::vec3 perTick(const float metersPerSecond)
  {
    return glm::vec3(metersPerSecond, 0, 0) * (PhysicsSystem::unitsPerMeter * tick);
  }

  // How far a body reaches from its center along x.
  float halfWidthOf(const Shape shape)
  {
    return shape == Shape::capsule ? 0.5f : 1.0f;
  }

  void addShape(const std::shared_ptr<Object>& object, const Shape shape)
  {
    switch (shape)
    {
      case Shape::sphere:
        fixtures::addSphereCollider(object, 1.0f);
        break;
      case Shape::box:
        fixtures::addBoxCollider(object);
        break;
      case Shape::capsule:
        fixtures::addCapsuleCollider(object, 0.5f, 2.0f);
        break;
    }
  }

  struct World {
    fixtures::Scene scene = fixtures::makeScene();
    CollisionSystem collisions;

    std::shared_ptr<Object> addWall(const glm::vec3& position = glm::vec3(0))
    {
      const auto wall = addObject(scene, "Wall", position, { 1, 20, 20 });
      fixtures::addBoxCollider(wall);

      return wall;
    }

    std::shared_ptr<Object> add(const Shape shape, const glm::vec3& position)
    {
      const auto object = addObject(scene, "Body", position, glm::vec3(1));
      addShape(object, shape);
      addBody(object, false);

      return object;
    }

    void step()
    {
      PhysicsSystem::fixedUpdate(*scene.objectManager, tick);
      collisions.fixedUpdate(*scene.objectManager, tick);
    }
  };

  std::shared_ptr<RigidBody> bodyOf(const std::shared_ptr<Object>& object)
  {
    return object->getComponent<RigidBody>(ComponentType::rigidBody);
  }

  struct Run {
    float distance;
    float speed;
    bool resetEveryTick = false;
    bool turnEveryTick = false;
  };

  // Runs long enough to cover the distance and settle, and returns the furthest the body's front reached.
  float furthestReach(World& world, const std::shared_ptr<Object>& object, const float halfWidth, const Run& run)
  {
    const int ticks = static_cast<int>(std::ceil(run.distance / perTick(run.speed).x)) + 20;
    float furthest = positionOf(object).x + halfWidth;

    for (int i = 0; i < ticks; ++i)
    {
      if (run.resetEveryTick)
      {
        bodyOf(object)->setVelocity(perTick(run.speed));
      }
      if (run.turnEveryTick)
      {
        // About the direction of travel, which leaves a box's front where it was.
        transformOf(object)->setRotation({ i % 2 == 0 ? 90.0f : 0.0f, 0, 0 });
      }

      world.step();
      furthest = std::max(furthest, positionOf(object).x + halfWidth);
    }

    return furthest;
  }

  void expectStoppedAtTheWall(const float furthest)
  {
    EXPECT_LE(furthest, wallFace + slop);
    EXPECT_GE(furthest, wallFace - slop);
  }

  void expectStoppedByTheWall(const Shape shape, const Run& run)
  {
    SCOPED_TRACE(::testing::Message() << "shape " << static_cast<int>(shape) << ", distance " << run.distance
                                      << ", speed " << run.speed);
    World world;
    world.addWall();
    const auto object = world.add(shape, { wallFace - halfWidthOf(shape) - run.distance, 0, 0 });
    bodyOf(object)->setVelocity(perTick(run.speed));

    expectStoppedAtTheWall(furthestReach(world, object, halfWidthOf(shape), run));
  }

  void expectMatrixStopped(const bool resetEveryTick, const bool turnEveryTick)
  {
    for (const auto shape : shapes)
    {
      for (const auto distance : distances)
      {
        for (const auto speed : speeds)
        {
          expectStoppedByTheWall(shape, { distance, speed, resetEveryTick, turnEveryTick });
        }
      }
    }
  }

  // Where a sphere at the origin, sent at 100 m/s past whatever setUp puts at x = 5, is after one tick.
  template <typename SetUp>
  float firstMovePast(SetUp setUp)
  {
    World world;
    const auto obstacle = world.addWall({ 5, 0, 0 });
    const auto object = world.add(Shape::sphere, { 0, 0, 0 });
    setUp(*obstacle, *object);
    bodyOf(object)->setVelocity(perTick(100));

    world.step();

    return positionOf(object).x;
  }

  std::shared_ptr<Collider> colliderOf(const Object& object)
  {
    return object.getComponent<Collider>(ComponentType::collider);
  }
}

TEST(FastBody, AVelocitySetOnceDoesNotCarryABodyThroughAWall)
{
  expectMatrixStopped(false, false);
}

TEST(FastBody, AVelocitySetEveryTickReachesTheWallAndStops)
{
  expectMatrixStopped(true, false);
}

TEST(FastBody, ABodyTurnedAndGivenAVelocityEveryTickReachesTheWallAndStops)
{
  expectMatrixStopped(true, true);
}

TEST(FastBody, ABodyTeleportedInFrontOfAWallWhileFastIsStopped)
{
  for (const auto shape : shapes)
  {
    SCOPED_TRACE(static_cast<int>(shape));
    World world;
    world.addWall();
    const auto object = world.add(shape, { -200, 0, 0 });
    bodyOf(object)->setVelocity(perTick(100));
    world.step();

    transformOf(object)->setPosition({ wallFace - halfWidthOf(shape) - 0.5f, 0, 0 });

    expectStoppedAtTheWall(furthestReach(world, object, halfWidthOf(shape), { 0.5f, 100 }));
  }
}

TEST(FastBody, ABodyAddedMidRunWithAVelocityIsStopped)
{
  for (const auto shape : shapes)
  {
    SCOPED_TRACE(static_cast<int>(shape));
    World world;
    world.addWall();
    world.add(Shape::box, { -100, 0, 0 });
    for (int i = 0; i < 5; ++i)
    {
      world.step();
    }

    const auto object = world.add(shape, { wallFace - halfWidthOf(shape) - 1.0f, 0, 0 });
    bodyOf(object)->setVelocity(perTick(200));

    expectStoppedAtTheWall(furthestReach(world, object, halfWidthOf(shape), { 1.0f, 200 }));
  }
}

TEST(FastBody, AColliderOnAChildIsStopped)
{
  World world;
  world.addWall();
  const auto object = addObject(world.scene, "Body", { -6, 0, 0 });
  addBody(object, false);
  addShape(fixtures::addChildObject(world.scene, "Shape", object), Shape::sphere);
  bodyOf(object)->setVelocity(perTick(200));

  expectStoppedAtTheWall(furthestReach(world, object, 1.0f, { 4.0f, 200 }));
}

TEST(FastBody, ABallTouchingARoundObstacleIsStopped)
{
  World world;
  fixtures::addSphereCollider(addObject(world.scene, "Post", { 0, 0, 0 }), 1.0f);
  const auto object = world.add(Shape::sphere, { -2, 0, 0 });
  bodyOf(object)->setVelocity(perTick(200));

  world.step();
  world.step();

  EXPECT_NEAR(positionOf(object).x, -2.0f, slop);
}

namespace {
  // A wall turned about y, so it is not lined up with a body moving along x.
  void expectTiltedWallStops(const Shape shape, const float thickness, const float angle)
  {
    for (const auto distance : { 0.5f, 4.0f, 20.0f })
    {
      for (const auto speed : speeds)
      {
        SCOPED_TRACE(::testing::Message() << "thickness " << thickness << ", angle " << angle << ", distance "
                                          << distance << ", speed " << speed);
        World world;
        const auto wall = addObject(world.scene, "Wall", { 0, 0, 0 }, { thickness * 0.5f, 500, 500 });
        transformOf(wall)->setRotation({ 0, angle, 0 });
        fixtures::addBoxCollider(wall);
        const auto normal = transformOf(wall)->getOrientation() * glm::vec3(1, 0, 0);
        const auto object = world.add(shape, { -2.0f - distance - thickness * 0.5f, 0, 0 });
        bodyOf(object)->setVelocity(perTick(speed));
        world.collisions.fixedUpdate(*world.scene.objectManager, tick);

        const int ticks = static_cast<int>(std::ceil((distance + 8.0f) / perTick(speed).x)) + 5;
        float nearest = -1000.0f;
        for (int i = 0; i < ticks; ++i)
        {
          world.step();
          nearest = std::max(nearest, glm::dot(positionOf(object), normal));
        }

        EXPECT_LT(nearest, 0.0f);
        // A box reaches furthest from its center, along its diagonal.
        EXPECT_GT(nearest, -thickness * 0.5f - 1.8f);
      }
    }
  }

  void expectTiltedWallsStop(const Shape shape)
  {
    for (const auto thickness : { 0.2f, 0.5f, 1.0f, 2.0f, 4.0f, 6.0f })
    {
      for (const auto angle : { 0.0f, 10.0f, 30.0f, 45.0f })
      {
        expectTiltedWallStops(shape, thickness, angle);
      }
    }
  }
}

TEST(FastBody, ATiltedWallStopsAFastSphere)
{
  expectTiltedWallsStop(Shape::sphere);
}

TEST(FastBody, ATiltedWallStopsAFastBox)
{
  expectTiltedWallsStop(Shape::box);
}

TEST(FastBody, ATiltedWallStopsAFastCapsule)
{
  expectTiltedWallsStop(Shape::capsule);
}

namespace {
  // A body that is itself tilted, so a corner, an end or a rim arrives first.
  enum class Tilted { box, rod, longRod, capsule, cylinder, hull };

  void addTilted(const std::shared_ptr<Object>& object, const Tilted kind)
  {
    switch (kind)
    {
      case Tilted::box:
        fixtures::addBoxCollider(object);
        break;
      case Tilted::rod:
        transformOf(object)->setScale({ 0.1f, 1.0f, 0.1f });
        fixtures::addBoxCollider(object);
        break;
      case Tilted::longRod:
        transformOf(object)->setScale({ 0.1f, 2.0f, 0.1f });
        fixtures::addBoxCollider(object);
        break;
      case Tilted::capsule:
        fixtures::addCapsuleCollider(object, 0.5f, 2.0f);
        break;
      case Tilted::cylinder:
        fixtures::addCylinderCollider(object, 0.5f, 2.0f);
        break;
      case Tilted::hull:
      {
        const auto hull = std::make_shared<ConvexMeshCollider>();
        object->addComponent(hull);
        ASSERT_TRUE(hull->setHull(convexFixtures::tetrahedron()));
        break;
      }
    }
  }

  struct TiltedHit {
    float thickness;
    float angle;
    float tilt;
    float gap;
    float speed;
  };

  // Whether the body's center stayed on its side of the wall.
  bool stopsTiltedBody(const Tilted kind, const TiltedHit& hit)
  {
    World world;
    const auto wall = addObject(world.scene, "Wall", { 0, 0, 0 }, { hit.thickness * 0.5f, 500, 500 });
    transformOf(wall)->setRotation({ 0, hit.angle, 0 });
    fixtures::addBoxCollider(wall);
    const auto normal = transformOf(wall)->getOrientation() * glm::vec3(1, 0, 0);
    const auto object = addObject(world.scene, "Body", { -50, 0, 0 });
    transformOf(object)->setRotation({ 0, 0, hit.tilt });
    addTilted(object, kind);
    addBody(object, false);
    const float front = colliderOf(*object)->getBoundingBox().maxX + 50.0f;
    transformOf(object)->setPosition({ -(hit.thickness * 0.5f + hit.gap + front), 0, 0 });
    bodyOf(object)->setVelocity(perTick(hit.speed));
    world.collisions.fixedUpdate(*world.scene.objectManager, tick);

    const int ticks = static_cast<int>(std::ceil((hit.gap + 8.0f) / perTick(hit.speed).x)) + 8;
    for (int i = 0; i < ticks; ++i)
    {
      world.step();
      if (!(glm::dot(positionOf(object), normal) < 0.0f))
      {
        return false;
      }
    }

    return true;
  }

  void expectTiltedBodyStops(const Tilted kind, const float thickness, const float angle)
  {
    for (const float tilt : { 0.0f, 10.0f, 15.0f, 20.0f, 45.0f })
    {
      for (const float gap : { 0.5f, 4.0f, 20.0f })
      {
        for (const float speed : { 7.0f, 10.0f, 20.0f, 30.0f, 60.0f, 100.0f, 200.0f })
        {
          EXPECT_TRUE(stopsTiltedBody(kind, { thickness, angle, tilt, gap, speed }))
            << "thickness " << thickness << ", angle " << angle << ", tilt " << tilt << ", gap " << gap << ", speed "
            << speed;
        }
      }
    }
  }

  void expectTiltedBodiesStop(const Tilted kind)
  {
    for (const float thickness : { 0.2f, 1.0f, 4.0f })
    {
      for (const float angle : { 0.0f, 30.0f })
      {
        expectTiltedBodyStops(kind, thickness, angle);
      }
    }
  }
}

TEST(FastBody, AWallStopsAFastTiltedBox)
{
  expectTiltedBodiesStop(Tilted::box);
}

TEST(FastBody, AWallStopsAFastTiltedRod)
{
  expectTiltedBodiesStop(Tilted::rod);
}

TEST(FastBody, AWallStopsAFastTiltedLongRod)
{
  expectTiltedBodiesStop(Tilted::longRod);
}

TEST(FastBody, AWallStopsAFastTiltedCapsule)
{
  expectTiltedBodiesStop(Tilted::capsule);
}

TEST(FastBody, AWallStopsAFastTiltedCylinder)
{
  expectTiltedBodiesStop(Tilted::cylinder);
}

TEST(FastBody, AWallStopsAFastTiltedHull)
{
  expectTiltedBodiesStop(Tilted::hull);
}

TEST(FastBody, ATerrainWallStopsAFastBall)
{
  constexpr float face = 120.0f;

  for (const auto speed : speeds)
  {
    SCOPED_TRACE(speed);
    World world;
    const auto ground = addObject(world.scene, "Terrain");
    const auto terrain = std::make_shared<Terrain>();
    const auto volume = std::make_shared<terrain::TerrainVolume>(terrainResting::voxel);
    terrainResting::fillField(*volume, [](const glm::vec3 p) { return std::max(face - p.x, p.x - face - 10.0f); });
    ground->addComponent(terrain);
    terrain->setVolume(volume);
    const auto object = world.add(Shape::sphere, { face - 9.0f, 40, 120 });
    bodyOf(object)->setVelocity(perTick(speed));

    const float furthest = furthestReach(world, object, 1.0f, { 8.0f, speed });

    EXPECT_LE(furthest, face + slop);
    EXPECT_GE(furthest, face - slop);
  }
}

namespace {
  constexpr float terrainFace = 120.0f;
  constexpr float terrainFloor = 40.0f;
  constexpr float terrainRiseStart = 100.0f;

  enum class Resting { sphere, box, capsule, hull, cylinder };

  constexpr std::array<Resting, 5> restingShapes{ Resting::sphere, Resting::box, Resting::capsule, Resting::hull,
                                                  Resting::cylinder };

  // Half the shape's extent along x and y.
  glm::vec2 restingHalfSize(const Resting shape)
  {
    return shape == Resting::capsule ? glm::vec2(0.5f, 1.0f) : glm::vec2(1.0f);
  }

  std::shared_ptr<Object> addResting(World& world, const Resting shape, const float x)
  {
    const auto object = addObject(world.scene, "Body", { x, terrainFloor + restingHalfSize(shape).y - 0.005f, 120 },
                                  glm::vec3(1));
    switch (shape)
    {
      case Resting::sphere:
        fixtures::addSphereCollider(object, 1.0f);
        break;
      case Resting::box:
        fixtures::addBoxCollider(object);
        break;
      case Resting::capsule:
        fixtures::addCapsuleCollider(object, 0.5f, 2.0f);
        break;
      case Resting::hull:
        object->addComponent(std::make_shared<ConvexMeshCollider>());
        break;
      case Resting::cylinder:
        fixtures::addCylinderCollider(object, 1.0f, 2.0f);
        break;
    }
    addBody(object, false);

    return object;
  }

  // A floor raised above terrainFloor, flat or rising by rise degrees from terrainRiseStart, with a wall 10 units
  // thick whose face is at terrainFace when walled.
  // The terrain holds its volume weakly, so the caller keeps what this returns.
  [[nodiscard]] std::shared_ptr<terrain::TerrainVolume> addTerrainGround(World& world, const bool walled,
                                                                         const float rise = 0.0f,
                                                                         const float raised = 0.0f)
  {
    const auto ground = addObject(world.scene, "Terrain");
    const auto terrain = std::make_shared<Terrain>();
    const auto volume = std::make_shared<terrain::TerrainVolume>(terrainResting::voxel);
    const float slope = std::tan(glm::radians(rise));
    terrainResting::fillField(*volume, [walled, slope, raised](const glm::vec3 p)
    {
      const float wall = std::max(terrainFace - p.x, p.x - terrainFace - 10.0f);
      const float height = p.y - terrainFloor - raised - std::max(0.0f, p.x - terrainRiseStart) * slope;

      return walled ? std::min(height, wall) : height;
    });
    ground->addComponent(terrain);
    terrain->setVolume(volume);

    return volume;
  }

  // A floor meeting a ramp that rises along x from terrainFace, and, when sided, a wall across z = 119.
  [[nodiscard]] std::shared_ptr<terrain::TerrainVolume> addTerrainRamp(World& world, const float degrees,
                                                                       const bool sided)
  {
    const auto ground = addObject(world.scene, "Terrain");
    const auto terrain = std::make_shared<Terrain>();
    const auto volume = std::make_shared<terrain::TerrainVolume>(terrainResting::voxel);
    const float sine = std::sin(glm::radians(degrees));
    const float cosine = std::cos(glm::radians(degrees));
    terrainResting::fillField(*volume, [sine, cosine, sided](const glm::vec3 p)
    {
      const float height = p.y - terrainFloor;
      const float open = std::min(height, cosine * height - sine * (p.x - terrainFace));

      return sided ? std::min(open, p.z - 119.0f) : open;
    });
    ground->addComponent(terrain);
    terrain->setVolume(volume);

    return volume;
  }

  // How far a sphere of radius 1 is from the ramp's surface, negative inside it.
  float rampGap(const std::shared_ptr<Object>& object, const float degrees)
  {
    const glm::vec3 p = positionOf(object);

    return std::cos(glm::radians(degrees)) * (p.y - terrainFloor)
           - std::sin(glm::radians(degrees)) * (p.x - terrainFace) - 1.0f;
  }
}

TEST(FastBody, ATerrainWallStopsAFastBallRestingOnTheSameTerrain)
{
  for (const auto shape : restingShapes)
  {
    for (const auto speed : speeds)
    {
      for (const auto distance : { 0.5f, 4.0f, 8.0f })
      {
        SCOPED_TRACE(::testing::Message() << "shape " << static_cast<int>(shape) << ", speed " << speed
                                          << ", distance " << distance);
        World world;
        const auto volume = addTerrainGround(world, true);
        const float halfWidth = restingHalfSize(shape).x;
        const auto object = addResting(world, shape, terrainFace - halfWidth - distance);
        bodyOf(object)->setVelocity(perTick(speed));
        world.collisions.fixedUpdate(*world.scene.objectManager, tick);

        const float furthest = furthestReach(world, object, halfWidth, { distance, speed });

        EXPECT_LE(furthest, terrainFace + slop);
        EXPECT_GE(furthest, terrainFace - slop);
        // Not thrown up the wall. The floor's blur at the foot of the wall can still lift a flat-sided body, and a
        // ball whose sweep is under a voxel and so not traced, so neither is held to its height.
        const bool round = shape == Resting::sphere || shape == Resting::capsule;
        if (round && perTick(speed).x > terrainResting::voxel)
        {
          EXPECT_NEAR(positionOf(object).y, terrainFloor + restingHalfSize(shape).y, 0.1f);
        }
      }
    }
  }
}

TEST(FastBody, AFastBodyRunsAlongAnOpenTerrainFloorUnhindered)
{
  for (const auto shape : restingShapes)
  {
    for (const bool walled : { false, true })
    {
      for (const auto speed : speeds)
      {
        SCOPED_TRACE(::testing::Message() << "shape " << static_cast<int>(shape) << ", walled " << walled
                                          << ", speed " << speed);
        World world;
        const auto volume = addTerrainGround(world, walled);
        // Over open floor, or leaving the wall behind it.
        const float direction = walled ? -1.0f : 1.0f;
        const auto object = addResting(world, shape, terrainFace - restingHalfSize(shape).x - 1.0f);
        const float start = positionOf(object).x;
        // Gravity, so a floor the body no longer meets shows in its height.
        bodyOf(object)->setDoGravity(true);
        bodyOf(object)->setVelocity(perTick(speed) * direction);
        world.collisions.fixedUpdate(*world.scene.objectManager, tick);

        for (int i = 1; i <= 3; ++i)
        {
          world.step();

          EXPECT_NEAR(positionOf(object).x, start + direction * perTick(speed).x * static_cast<float>(i), 0.05f);
          EXPECT_NEAR(positionOf(object).y, terrainFloor + restingHalfSize(shape).y, slop);
        }
      }
    }
  }
}

TEST(FastBody, AFastBodyWithNothingInItsWayMovesOnTheTickItsVelocityIsSet)
{
  World world;
  world.addWall({ -5, 0, 0 });
  const auto object = world.add(Shape::sphere, { 0, 0, 0 });
  bodyOf(object)->setVelocity(perTick(200));

  world.step();

  EXPECT_NEAR(positionOf(object).x, perTick(200).x, 1e-5f);
}

TEST(FastBody, ASlowVelocitySetNextToAWallMovesOnTheSameTick)
{
  World world;
  world.addWall();
  const auto object = world.add(Shape::sphere, { wallFace - 1.3f, 0, 0 });
  bodyOf(object)->setVelocity(perTick(5));

  world.step();

  EXPECT_GT(positionOf(object).x, wallFace - 1.1f);
}

TEST(FastBody, AMoveAlongAFloorIsNotDelayedButOneIntoAWallOnItIs)
{
  World world;
  // The floor's top is y = -1, where the box rests with the overlap a resting contact keeps.
  fixtures::addBoxCollider(addObject(world.scene, "Floor", { 0, -2, 0 }, { 100, 1, 100 }));
  const auto slider = world.add(Shape::box, { 0, -0.0005f, 0 });
  bodyOf(slider)->setVelocity(perTick(100));
  const auto stopped = world.add(Shape::box, { 0, -0.0005f, 50 });
  world.addWall({ 5, 0, 50 });
  bodyOf(stopped)->setVelocity(perTick(100));

  world.step();

  EXPECT_NEAR(positionOf(slider).x, perTick(100).x, 1e-4f);
  EXPECT_NEAR(positionOf(stopped).x, 0.0f, 1e-4f);
}

TEST(FastBody, ATriggerOrAFilteredLayerInTheWayDoesNotDelayAMove)
{
  const float full = perTick(100).x;

  EXPECT_NEAR(firstMovePast([](const Object&, const Object&) {}), 0.0f, 1e-5f);
  EXPECT_NEAR(firstMovePast([](const Object& obstacle, const Object&)
  {
    colliderOf(obstacle)->setIsTrigger(true);
  }), full, 1e-5f);
  EXPECT_NEAR(firstMovePast([](const Object& obstacle, const Object& body)
  {
    colliderOf(obstacle)->setLayer(1);
    colliderOf(body)->setMask(~(1u << 1));
  }), full, 1e-5f);
}

namespace {
  enum class Ground { box, sphere, terrain };

  constexpr float restingCenter = 0.995f;
  constexpr float groundHeight = 40.0f;

  void addGround(World& world, const Ground kind)
  {
    if (kind == Ground::box)
    {
      const auto ground = addObject(world.scene, "Ground", { 120, groundHeight - 1.0f, 120 }, { 20, 1, 20 });
      fixtures::addBoxCollider(ground);
    }
    else if (kind == Ground::sphere)
    {
      const auto ground = addObject(world.scene, "Ground", { 120, groundHeight - 5.0f, 120 }, glm::vec3(1));
      fixtures::addSphereCollider(ground, 5.0f);
    }
    else
    {
      const auto ground = addObject(world.scene, "Ground");
      const auto terrain = std::make_shared<Terrain>();
      const auto volume = std::make_shared<terrain::TerrainVolume>(terrainResting::voxel);
      terrainResting::fillField(*volume, [](const glm::vec3 p)
      {
        return p.y - groundHeight;
      });
      ground->addComponent(terrain);
      terrain->setVolume(volume);
    }
  }
}

TEST(FastBody, AFastBodyLaunchedOffWhatItRestsOnMovesOnTheSameTick)
{
  const glm::vec3 up(0, perTick(100).x, 0);

  for (const auto ground : { Ground::box, Ground::sphere, Ground::terrain })
  {
    for (const auto shape : shapes)
    {
      SCOPED_TRACE(::testing::Message() << "ground " << static_cast<int>(ground) << ", shape "
                                        << static_cast<int>(shape));
      World world;
      addGround(world, ground);
      const auto object = world.add(shape, { 120, groundHeight + restingCenter, 120 });
      bodyOf(object)->setDoGravity(true);

      // Every write differs from what the solve left, since gravity is in it.
      float height = positionOf(object).y;
      for (int i = 0; i < 3; ++i)
      {
        bodyOf(object)->setVelocity(up);
        world.step();

        EXPECT_NEAR(positionOf(object).y, height + up.y, 1e-3f);
        height = positionOf(object).y;
      }
    }
  }
}

TEST(FastBody, AFastBodyMovesThroughTheBodyAHingeKeepsItFromColliding)
{
  for (const bool collideConnected : { false, true })
  {
    SCOPED_TRACE(::testing::Message() << "collide connected " << collideConnected);
    World world;
    const auto object = world.add(Shape::sphere, { 0, 0, 0 });
    const auto other = world.add(Shape::sphere, { 0.5f, 0, 0 });
    const auto joint = std::make_shared<HingeJoint>();
    joint->setConnectedObject(other->getUUID());
    joint->setCollideConnected(collideConnected);
    object->addComponent(joint);
    bodyOf(object)->setVelocity(perTick(200));

    PhysicsSystem::fixedUpdate(*world.scene.objectManager, tick);

    EXPECT_NEAR(positionOf(object).x, collideConnected ? 0.0f : perTick(200).x, 1e-5f);
  }
}

// Turned, its bounds are far thicker than it is, and the move is short of half of them.
TEST(FastBody, ATurnedPlankSetMovingNextToAWallIsStoppedAtIt)
{
  World world;
  world.addWall();
  const auto object = addObject(world.scene, "Body", { -10, 0, 0 }, { 0.1f, 1, 4 });
  fixtures::addBoxCollider(object);
  addBody(object, false);
  transformOf(object)->setRotation({ 0, 30, 30 });

  const auto front = [&object]
  {
    return object->getComponent<Collider>(ComponentType::collider)->getBoundingBox().maxX;
  };
  const float gap = wallFace - 0.1f - front();
  transformOf(object)->move({ gap, 0, 0 });
  bodyOf(object)->setVelocity(perTick(6));

  float furthest = front();
  for (int i = 0; i < 20; ++i)
  {
    world.step();
    furthest = std::max(furthest, front());
  }

  EXPECT_LE(furthest, wallFace + slop);
  EXPECT_GE(furthest, wallFace - slop);
}

namespace {
  struct Drop {
    glm::vec3 scale;
    glm::vec3 rotation;
    float speed;
    float gap = 0.005f;
  };

  // A box about to touch the floor, whose top is at y = 0, moving down at speed meters per second.
  std::shared_ptr<Object> addDroppedBox(World& world, const Drop& drop)
  {
    const auto floor = addObject(world.scene, "Floor", { 0, -1, 0 }, { 20, 1, 20 });
    fixtures::addBoxCollider(floor);
    const auto object = addObject(world.scene, "Body", { 0, 10, 0 });
    transformOf(object)->setScale(drop.scale);
    transformOf(object)->setRotation(drop.rotation);
    fixtures::addBoxCollider(object);
    addBody(object, true);
    const float low = colliderOf(*object)->getBoundingBox().minY - 10.0f;
    transformOf(object)->setPosition({ 0, drop.gap - low, 0 });
    bodyOf(object)->setVelocity(glm::vec3(0, -drop.speed, 0) * (PhysicsSystem::unitsPerMeter * tick));

    return object;
  }

  // Degrees per second, just after the hit.
  float spinAfterLanding(const Drop& drop)
  {
    World world;
    const auto object = addDroppedBox(world, drop);
    world.step();

    return glm::length(bodyOf(object)->getAngularVelocity());
  }

  float heightOfUpAxisAfterFourSeconds(const Drop& drop)
  {
    World world;
    const auto object = addDroppedBox(world, drop);
    for (int i = 0; i < 200; ++i)
    {
      world.step();
    }

    return std::abs((transformOf(object)->getOrientation() * glm::vec3(0, 1, 0)).y);
  }

  const glm::vec3 droppedRod{ 0.1f, 1.0f, 0.1f };
}

TEST(FastBody, AFastLandingOnAnEdgeSpinsTheBodyUpToTheTurnLimit)
{
  // The limit is 0.12 radians a tick, about 344 degrees a second; unheld, this hit spins at 800.
  const float spin = spinAfterLanding({ glm::vec3(0.25f), { 30, 0, 0 }, 5.0f });

  EXPECT_GT(spin, 300.0f);
  EXPECT_LT(spin, 350.0f);
}

TEST(FastBody, ALandingSpinsTheSameHoweverTheSceneIsTurned)
{
  const float spin = spinAfterLanding({ droppedRod, { 35, 0, 0 }, 2.0f });

  EXPECT_NEAR(spinAfterLanding({ droppedRod, { 35, 45, 0 }, 2.0f }), spin, 1.0f);
}

TEST(FastBody, AnOrdinaryDropKeepsItsSpin)
{
  EXPECT_GT(spinAfterLanding({ droppedRod, { 35, 0, 0 }, 2.0f }), 200.0f);
  EXPECT_LT(heightOfUpAxisAfterFourSeconds({ droppedRod, { 35, 0, 0 }, 2.0f }), 0.05f);
}

TEST(FastBody, ATinyRodRestingTiltedOnItsEndTopples)
{
  EXPECT_LT(heightOfUpAxisAfterFourSeconds({ { 0.015f, 0.1f, 0.015f }, { 45, 0, 0 }, 0.0f, -0.001f }), 0.05f);
}

TEST(FastBody, ANearlyFlatFastLandingIsNotSpunUp)
{
  // Unheld, this spins at 506 degrees a second: drawing the levers in must not add to it.
  EXPECT_LT(spinAfterLanding({ glm::vec3(0.25f), { 10, 0, 0 }, 3.5f }), 520.0f);
}

TEST(FastBody, ACompoundBodyIsAsThickAsItsThickestCollider)
{
  World world;
  const auto object = addObject(world.scene, "Body", { 0, 0, 0 }, { 0.1f, 1.0f, 1.0f });
  fixtures::addBoxCollider(object);
  const auto body = addBody(object, false);
  EXPECT_NEAR(halfThicknessOf(*body), 0.1f, 1e-5f);

  const auto block = fixtures::addChildObject(world.scene, "Block", object);
  transformOf(block)->setScale({ 5.0f, 0.5f, 0.5f });
  fixtures::addBoxCollider(block);

  EXPECT_NEAR(halfThicknessOf(*body), 0.5f, 1e-5f);
}

TEST(FastBody, ATerrainWallBehindARisingTerrainFloorStopsAFastBody)
{
  constexpr float start = 107.0f;
  constexpr float rise = 1.0f;
  const float floorThere = terrainFloor + (start - terrainRiseStart) * std::tan(glm::radians(rise));

  for (const auto shape : restingShapes)
  {
    SCOPED_TRACE(::testing::Message() << "shape " << static_cast<int>(shape));
    World world;
    const auto volume = addTerrainGround(world, true, rise);
    const glm::vec2 half = restingHalfSize(shape);
    const auto object = addResting(world, shape, start);
    transformOf(object)->setPosition({ start, floorThere + half.y - 0.005f, 120.0f });
    bodyOf(object)->setVelocity(perTick(200));
    world.collisions.fixedUpdate(*world.scene.objectManager, tick);

    for (int i = 0; i < 20; ++i)
    {
      world.step();
      ASSERT_LE(positionOf(object).x + half.x, terrainFace + slop) << "tick " << i;
    }
  }
}

// A floor between lattice planes, so the cell at the foot of the wall blurs the two over more of the wall's height.
TEST(FastBody, ATerrainWallStopsAFastFlatSidedBodyOnAFloorOffTheLattice)
{
  constexpr float raised = 0.9f;
  constexpr float start = 107.0f;

  for (const auto shape : { Resting::box, Resting::hull, Resting::cylinder })
  {
    SCOPED_TRACE(::testing::Message() << "shape " << static_cast<int>(shape));
    World world;
    const auto volume = addTerrainGround(world, true, 0.0f, raised);
    const glm::vec2 half = restingHalfSize(shape);
    const auto object = addResting(world, shape, start);
    transformOf(object)->setPosition({ start, terrainFloor + raised + half.y - 0.005f, 120.0f });
    bodyOf(object)->setVelocity(perTick(100));
    world.collisions.fixedUpdate(*world.scene.objectManager, tick);

    for (int i = 0; i < 20; ++i)
    {
      world.step();
      // It can dip into the wall on the tick it arrives.
      ASSERT_LE(positionOf(object).x + half.x, terrainFace + 1.0f) << "tick " << i;
    }
  }
}

TEST(FastBody, ATerrainWallDoesNotThrowAFastCylinderUpIt)
{
  struct Run {
    float speed;
    float distance;
  };

  for (const auto run : { Run{ 30.0f, 8.0f }, Run{ 60.0f, 8.0f }, Run{ 100.0f, 4.0f }, Run{ 200.0f, 4.0f },
                         Run{ 200.0f, 8.0f } })
  {
    SCOPED_TRACE(::testing::Message() << "speed " << run.speed << ", distance " << run.distance);
    World world;
    const auto volume = addTerrainGround(world, true);
    const float halfWidth = restingHalfSize(Resting::cylinder).x;
    const auto object = addResting(world, Resting::cylinder, terrainFace - halfWidth - run.distance);
    const float height = positionOf(object).y;
    bodyOf(object)->setVelocity(perTick(run.speed));
    world.collisions.fixedUpdate(*world.scene.objectManager, tick);

    for (int i = 0; i < 60; ++i)
    {
      world.step();
      ASSERT_LE(positionOf(object).x + halfWidth, terrainFace + slop) << "tick " << i;
      ASSERT_NEAR(positionOf(object).y, height, 0.5f) << "tick " << i;
    }
  }
}

// The floor below holds nothing up until the ball reaches it, so the ramp must keep its own normal.
TEST(FastBody, AFastFallOntoATerrainRampAboveAFloorStaysOutOfIt)
{
  constexpr float degrees = 50.0f;
  constexpr float height = 2.0f;

  World world;
  const auto volume = addTerrainRamp(world, degrees, true);
  const float across = (std::cos(glm::radians(degrees)) * height - 1.0f) / std::sin(glm::radians(degrees));
  const auto object = addResting(world, Resting::sphere, terrainFace + across);
  transformOf(object)->setPosition({ terrainFace + across, terrainFloor + height, 120.0f });
  bodyOf(object)->setVelocity({ 0.0f, -12.0f, 0.0f });
  world.collisions.fixedUpdate(*world.scene.objectManager, tick);

  for (int i = 0; i < 20; ++i)
  {
    world.step();
    ASSERT_GE(rampGap(object, degrees), -0.5f) << "tick " << i;
  }
}

TEST(FastBody, AFastBallReachesATerrainSlopeSteeperThanASupport)
{
  constexpr float degrees = 50.0f;

  World world;
  const auto volume = addTerrainRamp(world, degrees, false);
  const float across = (std::cos(glm::radians(degrees)) - 1.0f) / std::sin(glm::radians(degrees));
  const auto object = addResting(world, Resting::sphere, terrainFace + across - 8.0f);
  bodyOf(object)->setVelocity(perTick(100));
  world.collisions.fixedUpdate(*world.scene.objectManager, tick);

  world.step();

  EXPECT_NEAR(rampGap(object, degrees), 0.0f, 0.5f);
}
