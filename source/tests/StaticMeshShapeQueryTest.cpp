#include <gtest/gtest.h>

#include "StaticMeshQueryTestHelpers.h"

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <random>
#include <string>
#include <vector>

namespace {
  using namespace staticMeshFixtures;

  struct Probe {
    const char* name;
    QueryShape shape;
    // From its center to its lowest point.
    float reach;
  };

  std::vector<Probe> shapesAt(const glm::vec3& center)
  {
    return { { "sphere", sphereShape(center), 0.5f },
             { "box", boxShape(center), 0.5f },
             { "turned box", boxShape(center, glm::vec3(0.5f), { 0, 30, 0 }), 0.5f },
             { "capsule", capsuleShape(center), 1.0f },
             { "lying capsule", capsuleShape(center, 0.5f, 1.0f, { 0, 0, 90 }), 0.5f } };
  }

  // Flat, its inner vertices jittered, so shared edges and corners lie everywhere.
  std::shared_ptr<Object> addFloor(const fixtures::Scene& scene, const Placing& placing = {})
  {
    Draw draw{ std::mt19937(7u) };

    return addMesh(scene, grid(8, draw), placing);
  }
}

TEST(StaticMeshShapeQueryTest, ShapesTouchingAFloorFromEitherSideOverlapIt)
{
  const auto scene = fixtures::makeScene();
  const auto object = addFloor(scene);

  for (const auto& [name, shape, reach] : shapesAt({ 4, 0, 4 }))
  {
    SCOPED_TRACE(name);
    auto away = shape;
    away.center.y = -5.0f;
    EXPECT_TRUE(overlapping(scene, away).empty());

    for (const float height : { reach, 0.5f * reach, -0.5f * reach })
    {
      auto on = shape;
      on.center.y = height;
      EXPECT_EQ(overlapping(scene, on), std::vector{ object->getUUID() }) << height;
    }
  }
}

TEST(StaticMeshShapeQueryTest, ShapesInsideAClosedMeshOverlapNothing)
{
  const auto scene = fixtures::makeScene();
  addMesh(scene, cube(), { .scale = glm::vec3(5) });

  for (const auto& [name, shape, reach] : shapesAt({ 1, -2, 0.5f }))
  {
    SCOPED_TRACE(name);
    EXPECT_TRUE(overlapping(scene, shape).empty());
  }
}

TEST(StaticMeshShapeQueryTest, AFlattenedOrMirroredFloorIsStillOverlapped)
{
  for (const glm::vec3 scale : { glm::vec3(-1, 1, 1), glm::vec3(2, 0, 2), glm::vec3(1, -1, 1) })
  {
    const auto scene = fixtures::makeScene();
    addFloor(scene, { .scale = scale });
    for (const auto& [name, shape, reach] : shapesAt({ 4 * scale.x, 0, 4 * scale.z }))
    {
      SCOPED_TRACE(std::string(name) + " " + std::to_string(scale.x) + std::to_string(scale.y));
      EXPECT_EQ(overlapping(scene, shape).size(), 1u);
    }
  }
}
