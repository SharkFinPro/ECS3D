#include <gtest/gtest.h>

#include "MeshFixtures.h"
#include "collisions/MeshContact.h"

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <cmath>
#include <memory>
#include <random>
#include <string>
#include <vector>

// Contacts and what they cost do not depend on how a plane is cut into triangles.
namespace {
  using namespace meshFixtures;
  using fixtures::addObject;
  using fixtures::transformOf;

  constexpr float half = 4.0f;

  [[nodiscard]] Geometry floorCut(const int across, const int over, const float jitter = 0.0f)
  {
    Geometry g;
    g.sheet({ -half, 0, -half }, { 0, 0, 2 * half }, { 2 * half, 0, 0 }, across, over, jitter);

    return g;
  }

  // The same floor with a square hole in its middle, each cell of side 2 * half / cuts.
  [[nodiscard]] Geometry holedFloor(const int cuts)
  {
    Geometry g;
    const int quarter = cuts / 4;
    const float cell = 2 * half / static_cast<float>(cuts);
    for (int i = 0; i < cuts; ++i)
    {
      for (int j = 0; j < cuts; ++j)
      {
        const bool hole = i >= quarter && i < cuts - quarter && j >= quarter && j < cuts - quarter;
        if (!hole)
        {
          g.sheet({ -half + cell * static_cast<float>(i), 0, -half + cell * static_cast<float>(j) }, { 0, 0, cell },
                  { cell, 0, 0 });
        }
      }
    }

    return g;
  }

  struct Pose {
    glm::vec3 at;
    glm::vec3 turn;
    glm::vec3 sweep;
  };

  // Poses that sink a little into the floor or hang just over it.
  [[nodiscard]] std::vector<Pose> poses(const uint32_t seed, const int count)
  {
    std::mt19937 engine(seed);
    const auto in = [&engine](const float low, const float high)
    {
      return low + (high - low) * static_cast<float>(engine() % 100000u) / 100000.0f;
    };

    std::vector<Pose> all;
    for (int i = 0; i < count; ++i)
    {
      all.push_back({ { in(-3.5f, 3.5f), in(0.0f, 0.9f), in(-3.5f, 3.5f) }, { in(0, 360), in(0, 360), in(0, 360) },
                      { in(-0.3f, 0.3f), in(-0.6f, 0.2f), in(-0.3f, 0.3f) } });
    }

    return all;
  }

  void expectSameContacts(const std::vector<collisions::Contact>& expected,
                          const std::vector<collisions::Contact>& actual, const std::string& what)
  {
    ASSERT_EQ(actual.size(), expected.size()) << what;
    for (size_t i = 0; i < expected.size(); ++i)
    {
      EXPECT_LT(glm::distance(actual[i].normal(), expected[i].normal()), 2e-3f) << what;
      EXPECT_NEAR(actual[i].overlap(), expected[i].overlap(), 2e-3f) << what;
      const auto points = expected[i].contactPoints();
      for (const auto& point : actual[i].contactPoints())
      {
        EXPECT_TRUE(std::ranges::any_of(points, [&point](const glm::vec3& other)
        {
          return glm::distance(point, other) < 1e-2f;
        })) << what << " point " << point.x << " " << point.y << " " << point.z;
      }
      EXPECT_EQ(actual[i].contactPoints().size(), points.size()) << what;
    }
  }

  // Every shape at the same poses against each way of cutting the same surface.
  void expectAlike(const Geometry& reference, const std::vector<Geometry>& others)
  {
    World expected(reference);
    std::vector<std::unique_ptr<World>> worlds;
    for (const auto& geometry : others)
    {
      worlds.push_back(std::make_unique<World>(geometry));
    }

    fixtures::Scene scene = fixtures::makeScene();
    for (const Shape shape : allShapes)
    {
      const auto object = addObject(scene, "body");
      const auto collider = addShape(object, shape);
      int met = 0;
      for (const Pose& pose : poses(11 + static_cast<uint32_t>(shape), 60))
      {
        transformOf(object)->setPosition(pose.at);
        transformOf(object)->setRotation(pose.turn);
        const auto contacts = collisions::findMeshContacts(*collider, *expected.mesh, pose.sweep);
        met += contacts.empty() ? 0 : 1;
        for (size_t i = 0; i < worlds.size(); ++i)
        {
          expectSameContacts(contacts, collisions::findMeshContacts(*collider, *worlds[i]->mesh, pose.sweep),
                             std::string(shapeNames[static_cast<size_t>(shape)]) + " cut " + std::to_string(i));
        }
        if (::testing::Test::HasFailure())
        {
          return;
        }
      }
      EXPECT_GT(met, 10) << shapeNames[static_cast<size_t>(shape)];
    }
  }
}

// Past the work it may take to find which edges carry on, edges are left outer, and the mesh still holds.
TEST(MeshCut, AMeshPiledOnItselfStillBuildsAndHolds)
{
  std::mt19937 engine(1);
  Geometry g;
  for (int i = 0; i < 2500; ++i)
  {
    const float z = static_cast<float>(engine() % 10000u) / 1000.0f - 5.0f;
    g.triangle({ -5, 0, z }, { 5, 0, -z + 0.5f }, { 5, 0, -z });
  }
  World world(g);
  const auto ball = world.add(Shape::sphere, { 0, 1, 0 });

  world.run(60);

  EXPECT_NEAR(ball.position().y, 0.5f, 0.02f);
}

TEST(MeshCut, AFloorGivesTheSameContactsHoweverItIsCut)
{
  Geometry shuffled = floorCut(40, 40, 0.6f);
  shuffled.shuffle(5);

  expectAlike(floorCut(1, 1), { floorCut(7, 7), floorCut(50, 50), shuffled });
}

TEST(MeshCut, AFloorWithAHoleGivesTheSameContactsHoweverItIsCut)
{
  Geometry shuffled = holedFloor(32);
  shuffled.shuffle(9);

  expectAlike(holedFloor(4), { holedFloor(16), shuffled });
}

TEST(MeshCut, ALargeRestingBodyOnAFinelyCutFloorMeetsOneFace)
{
  World world(floorCut(300, 300));
  const auto object = addObject(world.scene, "body", { 0, 3.99f, 0 }, glm::vec3(4.0f));
  const auto collider = fixtures::addBoxCollider(object);

  const auto probe = collisions::probeMesh(*collider, *world.mesh, { 0, -0.02f, 0 }, { 0, -0.02f, 0 });
  EXPECT_EQ(probe.contacts.size(), 1u);
  EXPECT_EQ(probe.faces, 1u);
  EXPECT_EQ(probe.touches, 1u);
}

TEST(MeshCut, AFastBodyOverRoughGroundLooksAtLittleOfIt)
{
  Geometry g = floorCut(80, 80);
  for (auto& position : g.positions)
  {
    const auto hash = static_cast<uint32_t>(position.x * 1000.0f) * 73856093u ^
                      static_cast<uint32_t>(position.z * 1000.0f) * 19349663u;
    position.y = static_cast<float>(hash % 1000u) / 1000.0f * 0.03f;
  }
  World world(g);
  const auto object = addObject(world.scene, "body", { 0, 0.53f, 0 }, glm::vec3(0.5f));
  const auto collider = fixtures::addBoxCollider(object);

  const auto probe = collisions::probeMesh(*collider, *world.mesh, { 20, 0, 0 }, { 20, 0, 0 });
  EXPECT_FALSE(probe.contacts.empty());
  EXPECT_GT(probe.faces, 100u);
  EXPECT_LT(probe.faces, 3000u) << "of " << g.indices.size() / 3;
}

TEST(MeshCut, AFastBodyTurnedByAWallStillMeetsTheFloorBesideItsPath)
{
  constexpr float wall = 1.2f;
  Geometry g;
  g.sheet({ -wall, 0, -wall }, { 0, 0, 2 * wall }, { 2 * wall, 0, 0 });
  g.sheet({ wall, 0, -wall }, { 0, 0, 2 * wall }, { 0, 3, 0 });
  World world(g);
  const auto body = world.add(Shape::disc, { 0, 1.5f, 0 });

  // The path alone leaves the floor behind long before it comes down to it.
  const auto contacts = collisions::findMeshContacts(*body.collider, *world.mesh, { 3.21f, -2.38f, 0 });

  EXPECT_TRUE(std::ranges::any_of(contacts, [](const auto& contact) { return contact.normal().y > 0.99f; }));
}

TEST(MeshCut, ASphereAndACapsuleRestOnAFloorOfVeryLargeTriangles)
{
  Geometry g;
  g.square({ 0, 0, 0 }, { 0, 1, 0 }, 1e7f);
  World world(g);
  const std::array bodies{ world.add(Shape::sphere, { 3, 1, 5 }), world.add(Shape::capsule, { -40, 2, 9 }),
                           world.add(Shape::rod, { 120, 2, -77 }) };

  world.run(100);

  EXPECT_NEAR(bodies[0].position().y, 0.5f, 0.02f);
  EXPECT_NEAR(bodies[1].position().y, 1.0f, 0.02f);
  EXPECT_NEAR(bodies[2].position().y, 1.0f, 0.02f);
}
