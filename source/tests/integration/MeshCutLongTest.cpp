#include <gtest/gtest.h>

#include "MeshCutFixtures.h"
#include "collisions/MeshContact.h"

#include <glm/vec3.hpp>
#include <random>

namespace {
  using namespace meshCutFixtures;
  using namespace meshFixtures;
  using fixtures::addObject;
}

// Past the work it may take to find which edges carry on, edges are left outer, and the mesh still holds.
TEST(MeshCutLong, AMeshPiledOnItselfStillBuildsAndHolds)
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

TEST(MeshCutLong, ALargeRestingBodyOnAFinelyCutFloorMeetsOneFace)
{
  World world(floorCut(300, 300));
  const auto object = addObject(world.scene, "body", { 0, 3.99f, 0 }, glm::vec3(4.0f));
  const auto collider = fixtures::addBoxCollider(object);

  const auto probe = collisions::probeMesh(*collider, *world.mesh, { 0, -0.02f, 0 }, { 0, -0.02f, 0 });
  EXPECT_EQ(probe.contacts.size(), 1u);
  EXPECT_EQ(probe.faces, 1u);
  EXPECT_EQ(probe.touches, 1u);
}
