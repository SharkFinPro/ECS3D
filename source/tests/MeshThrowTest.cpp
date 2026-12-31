#include <gtest/gtest.h>

#include "CollisionSystem.h"
#include "PhysicsSystem.h"
#include "PhysicsTestHelpers.h"
#include "TestScene.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/RigidBody.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/BoxCollider.h"
#include "objects/components/collisions/CapsuleCollider.h"
#include "objects/components/collisions/ConvexMeshCollider.h"
#include "objects/components/collisions/CylinderCollider.h"
#include "objects/components/collisions/SphereCollider.h"
#include "objects/components/collisions/StaticMeshCollider.h"

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <random>
#include <string>
#include <vector>

// Bodies on a static mesh held to the same bodies on box colliders of the same shape.
namespace {
  using fixtures::addObject;
  using fixtures::transformOf;
  using physicsFixtures::addBody;

  constexpr float tick = 1.0f / 50.0f;
  constexpr float root2 = 1.41421356f;

  enum class Shape { sphere, box, capsule, cylinder, hull };
  constexpr std::array<const char*, 5> shapeNames{ "sphere", "box", "capsule", "cylinder", "hull" };

  struct Geometry {
    std::vector<glm::vec3> positions;
    std::vector<uint32_t> indices;

    // Wound to face along normal.
    void quad(glm::vec3 a, glm::vec3 b, glm::vec3 c, glm::vec3 d, const glm::vec3& normal)
    {
      if (glm::dot(glm::cross(b - a, c - a), normal) < 0.0f)
      {
        std::swap(a, d);
        std::swap(b, c);
      }
      const auto first = static_cast<uint32_t>(positions.size());
      positions.insert(positions.end(), { a, b, c, d });
      indices.insert(indices.end(), { first, first + 1, first + 2, first, first + 2, first + 3 });
    }

    // A rectangle of the plane y = height, facing up.
    void floor(const float x0, const float x1, const float z0, const float z1, const float height = 0.0f)
    {
      quad({ x0, height, z0 }, { x1, height, z0 }, { x1, height, z1 }, { x0, height, z1 }, { 0, 1, 0 });
    }

    void solid(const glm::vec3& low, const glm::vec3& high)
    {
      for (int axis = 0; axis < 3; ++axis)
      {
        for (const float side : { low[axis], high[axis] })
        {
          const int u = (axis + 1) % 3;
          const int v = (axis + 2) % 3;
          std::array<glm::vec3, 4> corner{ low, high, high, low };
          corner[1][u] = high[u];
          corner[1][v] = low[v];
          corner[2][u] = high[u];
          corner[2][v] = high[v];
          corner[3][u] = low[u];
          corner[3][v] = high[v];
          corner[0][u] = low[u];
          corner[0][v] = low[v];
          for (auto& point : corner)
          {
            point[axis] = side;
          }
          glm::vec3 normal(0);
          normal[axis] = side == high[axis] ? 1.0f : -1.0f;
          quad(corner[0], corner[1], corner[2], corner[3], normal);
        }
      }
    }
  };

  struct Body {
    std::shared_ptr<Object> object;
    std::shared_ptr<RigidBody> body;
    std::shared_ptr<Collider> collider;

    [[nodiscard]] glm::vec3 position() const
    {
      return transformOf(object)->getPosition();
    }
  };

  struct World {
    fixtures::Scene scene = fixtures::makeScene();
    CollisionSystem collisions;
    std::shared_ptr<StaticMeshCollider> mesh;

    World() = default;

    explicit World(const Geometry& geometry)
    {
      const auto ground = addObject(scene, "Ground");
      mesh = std::make_shared<StaticMeshCollider>();
      ground->addComponent(mesh);
      EXPECT_TRUE(mesh->setMesh(geometry.positions, geometry.indices));
    }

    void block(const glm::vec3& center, const glm::vec3& half, const float roll = 0.0f)
    {
      const auto object = addObject(scene, "block", center, half);
      fixtures::addBoxCollider(object);
      transformOf(object)->setRotation({ 0, 0, roll });
    }

    Body add(const Shape shape, const glm::vec3& at, const glm::vec3& turn = glm::vec3(0))
    {
      const bool halved = shape == Shape::box || shape == Shape::hull;
      const auto object = addObject(scene, "body", at, glm::vec3(halved ? 0.5f : 1.0f));
      transformOf(object)->setRotation(turn);

      std::shared_ptr<Collider> collider;
      switch (shape)
      {
        case Shape::sphere:
          collider = fixtures::addSphereCollider(object, 0.5f);
          break;
        case Shape::box:
          collider = fixtures::addBoxCollider(object);
          break;
        case Shape::capsule:
          collider = fixtures::addCapsuleCollider(object, 0.5f, 2.0f);
          break;
        case Shape::cylinder:
          collider = fixtures::addCylinderCollider(object, 0.5f, 1.0f);
          break;
        case Shape::hull:
          collider = std::make_shared<ConvexMeshCollider>();
          object->addComponent(collider);
          break;
      }

      return { object, addBody(object, true), collider };
    }

    void step()
    {
      PhysicsSystem::fixedUpdate(*scene.objectManager, tick);
      collisions.fixedUpdate(*scene.objectManager, tick);
    }
  };

  // std's distributions differ between standard libraries.
  struct Random {
    std::mt19937 engine;

    explicit Random(const uint32_t seed) : engine(seed) {}

    float between(const float low, const float high)
    {
      return low + (high - low) * static_cast<float>(engine() % 100000u) / 100000.0f;
    }
  };

  enum class Place { floorCorner, threeWalls, room, trench, ledge };
  constexpr std::array<Place, 5> allPlaces{ Place::floorCorner, Place::threeWalls, Place::room, Place::trench,
                                            Place::ledge };
  constexpr std::array<const char*, 5> placeNames{ "floor and wall", "three walls", "room", "trench", "ledge" };

  constexpr float wide = 12.0f;

  [[nodiscard]] Geometry geometryOf(const Place place)
  {
    Geometry g;
    switch (place)
    {
      case Place::floorCorner:
      case Place::threeWalls:
        g.floor(-wide, wide, -wide, wide);
        g.quad({ wide, 0, -wide }, { wide, 0, wide }, { wide, 10, wide }, { wide, 10, -wide }, { -1, 0, 0 });
        if (place == Place::threeWalls)
        {
          g.quad({ -wide, 0, wide }, { wide, 0, wide }, { wide, 10, wide }, { -wide, 10, wide }, { 0, 0, -1 });
        }
        break;
      case Place::room:
        g.floor(-4, 4, -4, 4);
        g.quad({ -4, 8, -4 }, { 4, 8, -4 }, { 4, 8, 4 }, { -4, 8, 4 }, { 0, -1, 0 });
        for (const float side : { -4.0f, 4.0f })
        {
          g.quad({ side, 0, -4 }, { side, 0, 4 }, { side, 8, 4 }, { side, 8, -4 }, { -side, 0, 0 });
          g.quad({ -4, 0, side }, { 4, 0, side }, { 4, 8, side }, { -4, 8, side }, { 0, 0, -side });
        }
        break;
      case Place::trench:
        g.quad({ 0, 0, -wide }, { 10, 10, -wide }, { 10, 10, wide }, { 0, 0, wide }, { -1, 1, 0 });
        g.quad({ 0, 0, -wide }, { -10, 10, -wide }, { -10, 10, wide }, { 0, 0, wide }, { 1, 1, 0 });
        break;
      case Place::ledge:
        g.solid({ -8, -1, -8 }, { 0, 0, 8 });
        g.floor(-wide, wide, -wide, wide, -4.0f);
        break;
    }

    return g;
  }

  void addBlocks(World& world, const Place place)
  {
    switch (place)
    {
      case Place::floorCorner:
      case Place::threeWalls:
        world.block({ 0, -1, 0 }, { wide, 1, wide });
        world.block({ wide + 1, 5, 0 }, { 1, 5, wide });
        if (place == Place::threeWalls)
        {
          world.block({ 0, 5, wide + 1 }, { wide, 5, 1 });
        }
        break;
      case Place::room:
        world.block({ 0, -1, 0 }, { 6, 1, 6 });
        world.block({ 0, 9, 0 }, { 6, 1, 6 });
        for (const float side : { -5.0f, 5.0f })
        {
          world.block({ side, 4, 0 }, { 1, 4, 4 });
          world.block({ 0, 4, side }, { 4, 4, 1 });
        }
        break;
      case Place::trench:
        world.block({ 5 + root2 * 0.5f, 5 - root2 * 0.5f, 0 }, { 5 * root2, 1, wide }, 45.0f);
        world.block({ -5 - root2 * 0.5f, 5 - root2 * 0.5f, 0 }, { 5 * root2, 1, wide }, -45.0f);
        break;
      case Place::ledge:
        world.block({ -4, -0.5f, 0 }, { 4, 0.5f, 8 });
        world.block({ 0, -5, 0 }, { wide, 1, wide });
        break;
    }
  }

  [[nodiscard]] bool isThroughWall(const float across, const float height, const float along)
  {
    return across > wide && std::abs(along) < wide && height > 0.0f && height < 10.0f;
  }

  [[nodiscard]] bool isInSlab(const glm::vec3& p)
  {
    return p.x < 0.0f && p.x > -8.0f && std::abs(p.z) < 8.0f && p.y < 0.0f && p.y > -1.0f;
  }

  [[nodiscard]] bool isUnder(const glm::vec3& p, const float height)
  {
    return std::max(std::abs(p.x), std::abs(p.z)) < wide && p.y < height;
  }

  [[nodiscard]] bool isOutsideRoom(const glm::vec3& p)
  {
    return p.y < 0.0f || p.y > 8.0f || std::max(std::abs(p.x), std::abs(p.z)) > 4.0f;
  }

  [[nodiscard]] bool isBelowTrench(const glm::vec3& p)
  {
    return std::abs(p.x) < 9.0f && isUnder(p, std::abs(p.x));
  }

  // Whether the middle of a body has gone through a surface. Sliding off the open edge of one is not that.
  [[nodiscard]] bool isOutside(const Place place, const glm::vec3& p)
  {
    const bool throughX = isThroughWall(p.x, p.y, p.z);
    switch (place)
    {
      case Place::floorCorner:
      case Place::threeWalls:
        return isUnder(p, 0.0f) || throughX || (place == Place::threeWalls && isThroughWall(p.z, p.y, p.x));
      case Place::room:
        return isOutsideRoom(p);
      case Place::trench:
        return isBelowTrench(p);
      case Place::ledge:
        return isUnder(p, -4.0f) || isInSlab(p);
    }

    return false;
  }

  struct Throw {
    glm::vec3 at{ 0 };
    glm::vec3 velocity{ 0 };
    glm::vec3 turn{ 0 };
  };

  // A start clear of every surface and a velocity per tick from a crawl to several body sizes.
  [[nodiscard]] Throw throwInto(const Place place, const Shape shape, Random& random)
  {
    const float clear = shape == Shape::capsule ? 1.7f : 1.0f;
    const float speed = random.between(0.0f, 1.0f) < 0.3f ? random.between(0.02f, 0.3f) : random.between(0.3f, 3.0f);

    Throw t;
    t.turn = { random.between(0, 360), random.between(0, 360), random.between(0, 360) };
    glm::vec3 aim(random.between(0.2f, 1.0f), random.between(-1.0f, 0.1f), random.between(-0.4f, 0.4f));
    switch (place)
    {
      case Place::floorCorner:
      case Place::threeWalls:
      {
        const float z = place == Place::threeWalls ? wide - clear - random.between(0.0f, 3.0f) : 0.0f;
        t.at = { wide - clear - random.between(0.0f, 3.0f), clear + random.between(0.0f, 2.0f), z };
        aim.z = place == Place::threeWalls ? random.between(0.2f, 1.0f) : aim.z;
        break;
      }
      case Place::room:
      {
        const float side = 4.0f - clear;
        t.at = { random.between(-side, side), random.between(clear, 8.0f - clear), random.between(-side, side) };
        aim = { random.between(-1, 1), random.between(-1, 1), random.between(-1, 1) };
        break;
      }
      case Place::trench:
      {
        const float x = random.between(-3.0f, 3.0f);
        t.at = { x, std::abs(x) + clear * root2 + random.between(0.0f, 2.0f), 0.0f };
        aim.x = random.between(-1.0f, 1.0f);
        break;
      }
      case Place::ledge:
      {
        t.at = { random.between(-3.0f, 2.0f), clear + random.between(0.0f, 1.0f), 0.0f };
        aim.x = random.between(-1.0f, 1.0f);
        break;
      }
    }
    t.velocity = glm::normalize(aim + glm::vec3(0, 0, 1e-3f)) * speed;

    return t;
  }

  struct Outcome {
    bool escaped = false;
    glm::vec3 end{ 0 };
  };

  [[nodiscard]] Outcome run(World world, const Place place, const Shape shape, const Throw& t, const int ticks)
  {
    const Body body = world.add(shape, t.at, t.turn);
    body.body->setVelocity(t.velocity);
    world.collisions.fixedUpdate(*world.scene.objectManager, tick);

    Outcome outcome;
    for (int i = 0; i < ticks && !outcome.escaped; ++i)
    {
      world.step();
      outcome.escaped = isOutside(place, body.position());
    }
    outcome.end = body.position();

    return outcome;
  }

  struct Tally {
    int meshEscapes = 0;
    int boxEscapes = 0;
    int apart = 0;
    std::string first;
  };

  [[nodiscard]] Tally throwAt(const Place place, const int throws, const uint32_t seed)
  {
    Tally tally;
    Random random(seed);
    const Geometry geometry = geometryOf(place);
    for (int i = 0; i < throws; ++i)
    {
      const auto shape = static_cast<Shape>(i % 5);
      const Throw t = throwInto(place, shape, random);

      World boxes;
      addBlocks(boxes, place);
      const Outcome onMesh = run(World(geometry), place, shape, t, 150);
      const Outcome onBoxes = run(std::move(boxes), place, shape, t, 150);

      tally.meshEscapes += onMesh.escaped && !onBoxes.escaped;
      tally.boxEscapes += onBoxes.escaped;
      tally.apart += !onMesh.escaped && !onBoxes.escaped && glm::distance(onMesh.end, onBoxes.end) > 1.0f;
      if (onMesh.escaped && !onBoxes.escaped && tally.first.empty())
      {
        tally.first = std::string(shapeNames[i % 5]) + " at (" + std::to_string(t.at.x) + ", " +
                      std::to_string(t.at.y) + ", " + std::to_string(t.at.z) + ") v (" + std::to_string(t.velocity.x) +
                      ", " + std::to_string(t.velocity.y) + ", " + std::to_string(t.velocity.z) + ")";
      }
    }

    return tally;
  }

  void expectThrownBodiesStayIn(const int throws, const uint32_t seed)
  {
    for (const Place place : allPlaces)
    {
      const Tally tally = throwAt(place, throws, seed);
      std::printf("%-15s mesh escapes %d, box escapes %d, apart %d of %d\n", placeNames[static_cast<size_t>(place)],
                  tally.meshEscapes, tally.boxEscapes, tally.apart, throws);
      EXPECT_EQ(tally.meshEscapes, 0) << placeNames[static_cast<size_t>(place)] << ", " << tally.first;
    }
  }

  TEST(MeshThrow, ThrownBodiesStayOnTheSideTheyStartedOn)
  {
    expectThrownBodiesStayIn(60, 3);
  }

  TEST(MeshThrow, DISABLED_ManyThrownBodiesStayOnTheSideTheyStartedOn)
  {
    for (const uint32_t seed : { 3u, 17u, 101u, 4099u })
    {
      expectThrownBodiesStayIn(500, seed);
    }
  }

  // The floor stops the sphere first, so it meets the wall only as turned by the floor.
  TEST(MeshThrow, AFastBodyDoesNotLeaveThroughTheSecondSurfaceOfACorner)
  {
    Geometry g;
    g.floor(-10, 10, -10, 10);
    g.quad({ 10, 0, -10 }, { 10, 0, 10 }, { 10, 10, 10 }, { 10, 10, -10 }, { -1, 0, 0 });
    for (const float scale : { 1.0f, 0.6f, 0.3f, 0.2f })
    {
      World world(g);
      const Body body = world.add(Shape::sphere, { 10 - 2.077f * scale, 0.5f + 0.265f * scale, 0 });
      body.body->setVelocity(glm::vec3(3.452f, -2.933f, 0) * scale);
      world.collisions.fixedUpdate(*world.scene.objectManager, tick);
      for (int i = 0; i < 100; ++i)
      {
        world.step();
        ASSERT_LT(body.position().x, 10.0f) << scale;
        ASSERT_GT(body.position().y, 0.0f) << scale;
      }
    }
  }

  // Each goes past the ledge's edge more than its own size in a tick: one is turned there, one comes through the top.
  TEST(MeshThrow, AFastBodyPastALedgesEdgeDoesNotEndUpInTheLedge)
  {
    const Geometry geometry = geometryOf(Place::ledge);
    const Throw box{ { 0.9644f, 1.2169f, 0 }, { -1.4116f, -1.8811f, -0.6097f }, { 171.1584f, 169.1208f, 96.6132f } };
    const Throw hull{ { 0.3165f, 1.9634f, 0 }, { -0.8156f, -1.5016f, 0.9400f }, { 292.1796f, 58.4136f, 350.5968f } };

    EXPECT_FALSE(run(World(geometry), Place::ledge, Shape::box, box, 150).escaped);
    EXPECT_FALSE(run(World(geometry), Place::ledge, Shape::hull, hull, 150).escaped);
  }

  // Strips a unit wide whose cuts do not meet those of the strips beside them.
  [[nodiscard]] Geometry tJunctionFloor()
  {
    Geometry g;
    for (int i = -10; i < 10; ++i)
    {
      const float x = static_cast<float>(i);
      const float offset = (i & 1) != 0 ? 0.37f : 0.0f;
      if (offset > 0.0f)
      {
        g.floor(x, x + 1, -10, -10 + offset);
      }
      for (int cell = 0; cell < 20; ++cell)
      {
        const float z = -10 + offset + static_cast<float>(cell);
        g.floor(x, x + 1, z, std::min(z + 1, 10.0f));
      }
    }

    return g;
  }

  [[nodiscard]] Geometry fineFloor()
  {
    Geometry g;
    constexpr int cells = 100;
    constexpr float size = 0.2f;
    for (int i = 0; i < cells; ++i)
    {
      for (int j = 0; j < cells; ++j)
      {
        const float x = -10 + size * static_cast<float>(i);
        const float z = -10 + size * static_cast<float>(j);
        g.floor(x, x + size, z, z + size);
      }
    }

    return g;
  }

  struct Ride {
    float off = 0.0f; // the furthest the middle strays from its resting height
    float lift = 0.0f;
  };

  [[nodiscard]] Ride slide(World world, const Shape shape, const float speed)
  {
    const glm::vec3 turn(0, 0, shape == Shape::capsule ? 90.0f : 0.0f);
    const Body body = world.add(shape, { -6, 0.5f, 0.1f }, turn);
    for (int i = 0; i < 25; ++i)
    {
      world.step();
    }
    body.body->setVelocity(glm::vec3(0.8f, 0, 0.6f) * speed);

    Ride ride;
    for (int i = 0; i < 100 && std::max(std::abs(body.position().x), std::abs(body.position().z)) < 8.5f; ++i)
    {
      world.step();
      ride.off = std::max(ride.off, std::abs(body.position().y - 0.5f));
      ride.lift = std::max(ride.lift, std::abs(body.body->getVelocity().y));
    }

    return ride;
  }

  void expectAsSmoothAsABoxFloor(const Geometry& geometry)
  {
    for (int shape = 0; shape < 5; ++shape)
    {
      for (const float speed : { 0.05f, 0.2f, 0.4f, 1.0f })
      {
        World boxes;
        boxes.block({ 0, -1, 0 }, { 11.5f, 1, 11.5f });
        const Ride onBox = slide(std::move(boxes), static_cast<Shape>(shape), speed);
        const Ride onMesh = slide(World(geometry), static_cast<Shape>(shape), speed);

        EXPECT_LT(onMesh.off, onBox.off + 0.005f) << shapeNames[shape] << " at " << speed;
        EXPECT_LT(onMesh.lift, onBox.lift + 0.005f) << shapeNames[shape] << " at " << speed;
      }
    }
  }

  TEST(MeshThrow, SlidingOverTJunctionsIsAsSmoothAsABoxFloor)
  {
    expectAsSmoothAsABoxFloor(tJunctionFloor());
  }

  TEST(MeshThrow, SlidingOverAFinelyCutFloorIsAsSmoothAsABoxFloor)
  {
    expectAsSmoothAsABoxFloor(fineFloor());
  }

  TEST(MeshThrow, AFastBodyStopsAtAWallOneTriangleThick)
  {
    Geometry g;
    g.floor(-20, 20, -20, 20);
    g.quad({ 5, 0, -5 }, { 5, 0, 5 }, { 5, 6, 5 }, { 5, 6, -5 }, { -1, 0, 0 });
    for (int shape = 0; shape < 5; ++shape)
    {
      for (const float speed : { 1.0f, 2.5f, 6.0f, 20.0f })
      {
        World world(g);
        const Body body = world.add(static_cast<Shape>(shape), { 0, 1.7f, 0 });
        body.body->setVelocity({ speed, 0, 0 });
        world.collisions.fixedUpdate(*world.scene.objectManager, tick);
        for (int i = 0; i < 30; ++i)
        {
          world.step();
          ASSERT_LT(body.position().x, 5.0f) << shapeNames[shape] << " at " << speed;
        }
      }
    }
  }
}
