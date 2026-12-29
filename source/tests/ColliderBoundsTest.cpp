#include <gtest/gtest.h>

#include "TestScene.h"
#include "objects/Object.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/BoxCollider.h"
#include "objects/components/collisions/ConvexMeshCollider.h"
#include "objects/components/collisions/Terrain.h"
#include "objects/components/collisions/ConvexHullValidation.h"
#include "queries/ColliderBounds.h"
#include "queries/HullQueries.h"

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <cmath>
#include <memory>
#include <utility>
#include <vector>

namespace {
  std::shared_ptr<Object> placed(const fixtures::Scene& scene)
  {
    const auto object = fixtures::addObject(scene, "Shape", { 3.0f, -2.0f, 5.0f }, { 2.0f, 1.5f, 0.5f });
    fixtures::transformOf(object)->setRotation({ 30.0f, 45.0f, 60.0f });
    return object;
  }

  // The support point along an axis is the shape's furthest reach that way, so the box has to hold it.
  void expectHoldsTheShape(const std::shared_ptr<Object>& object)
  {
    const auto bounds = queryBounds(*object);
    ASSERT_TRUE(bounds.has_value());

    const auto collider = object->getComponent<Collider>(ComponentType::collider);
    for (int axis = 0; axis < 3; ++axis)
    {
      glm::vec3 direction(0.0f);
      direction[axis] = 1.0f;
      EXPECT_GE(bounds->max[axis] + 1.0e-4f, collider->findFurthestPoint(direction)[axis]);
      EXPECT_LE(bounds->min[axis] - 1.0e-4f, collider->findFurthestPoint(-direction)[axis]);
    }
  }

  // Lists each triangle from its sharpest corner, the one the degeneracy threshold is measured at.
  void startAtSharpestCorners(ConvexHull& hull)
  {
    for (size_t first = 0; first < hull.indices.size(); first += 3)
    {
      const auto oppositeEdge = [&](const size_t corner)
      {
        return glm::distance(hull.vertices[hull.indices[first + (corner + 1) % 3]],
                             hull.vertices[hull.indices[first + (corner + 2) % 3]]);
      };
      size_t sharpest = oppositeEdge(1) < oppositeEdge(0) ? 1 : 0;
      sharpest = oppositeEdge(2) < oppositeEdge(sharpest) ? 2 : sharpest;
      const auto begin = hull.indices.begin() + static_cast<std::ptrdiff_t>(first);
      std::rotate(begin, begin + static_cast<std::ptrdiff_t>(sharpest), begin + 3);
    }
  }

  std::shared_ptr<Object> withHull(const fixtures::Scene& scene, ConvexHull hull)
  {
    const auto object = fixtures::addObject(scene, "Hull");
    const auto collider = std::make_shared<ConvexMeshCollider>();
    object->addComponent(collider);
    EXPECT_TRUE(collider->setHull(std::move(hull)));
    return object;
  }

  // Whether the exact ray test hits the object's hull from there.
  bool isHit(const std::shared_ptr<Object>& object, const glm::vec3& origin, const glm::vec3& dir)
  {
    const auto collider = std::dynamic_pointer_cast<ConvexMeshCollider>(
      object->getComponent<Collider>(ComponentType::collider));
    float t = 0.0f;
    glm::vec3 normal(0.0f);
    return hullQueries::rayHull(origin, dir, collider->getWorldVertices(), collider->getHull().indices, 100.0f, t,
                                normal);
  }
}

TEST(ColliderBoundsTest, HoldsEveryAnalyticShapeUnderATurnedScaledParent)
{
  const auto scene = fixtures::makeScene();
  const auto parent = placed(scene);

  for (int shape = 0; shape < 5; ++shape)
  {
    SCOPED_TRACE(shape);
    const auto object = fixtures::addChildObject(scene, "Child", parent);
    fixtures::transformOf(object)->setRotation({ 10.0f, 20.0f, 30.0f });
    switch (shape)
    {
      case 0: fixtures::addBoxCollider(object); break;
      case 1: fixtures::addSphereCollider(object, 1.25f); break;
      case 2: fixtures::addCapsuleCollider(object, 0.5f, 4.0f); break;
      case 3: fixtures::addCylinderCollider(object, 0.75f, 3.0f); break;
      default: object->addComponent(std::make_shared<ConvexMeshCollider>()); break;
    }

    expectHoldsTheShape(object);
  }
}

TEST(ColliderBoundsTest, HasNoBoxForAShapeItCannotTrust)
{
  const auto scene = fixtures::makeScene();
  const auto flat = placed(scene);
  fixtures::addBoxCollider(flat);
  const auto terrain = placed(scene);
  terrain->addComponent(std::make_shared<Terrain>());
  const auto bare = placed(scene);

  ASSERT_TRUE(queryBounds(*flat).has_value());
  fixtures::transformOf(flat)->setScale({ 0.0f, 1.0f, 1.0f });

  EXPECT_FALSE(queryBounds(*flat).has_value());
  EXPECT_FALSE(queryBounds(*terrain).has_value());
  EXPECT_FALSE(queryBounds(*bare).has_value());
}

TEST(ColliderBoundsTest, HasNoBoxForAHullItsFacesDoNotClose)
{
  const auto scene = fixtures::makeScene();
  ConvexHull open = makeUnitCubeHull();
  // The first two triangles are the +X face.
  open.indices.erase(open.indices.begin(), open.indices.begin() + 6);
  const auto object = withHull(scene, open);

  ASSERT_TRUE(isHit(object, { 10.0f, 0.0f, 0.0f }, { -1.0f, 0.0f, 0.0f }));
  EXPECT_FALSE(queryBounds(*object).has_value());

  const auto collider = std::dynamic_pointer_cast<ConvexMeshCollider>(
    object->getComponent<Collider>(ComponentType::collider));
  ASSERT_TRUE(collider->setHull(makeUnitCubeHull()));
  EXPECT_TRUE(queryBounds(*object).has_value());
}

TEST(ColliderBoundsTest, HasNoBoxForAClosedHullWithFacesTooThinToTest)
{
  const auto scene = fixtures::makeScene();
  ConvexHull beam = makeUnitCubeHull();
  for (auto& vertex : beam.vertices)
  {
    vertex *= glm::vec3(5000.0f, 1.0e-3f, 1.0e-3f);
  }
  startAtSharpestCorners(beam);
  const auto object = withHull(scene, beam);
  ConvexHull cube = makeUnitCubeHull();
  startAtSharpestCorners(cube);

  // With the four long faces skipped, only the ends confine it: a ray ten units off still hits.
  ASSERT_TRUE(isHit(object, { 0.0f, 10.0f, 0.0f }, { 0.0f, -1.0f, 0.0f }));
  EXPECT_FALSE(queryBounds(*object).has_value());
  EXPECT_TRUE(queryBounds(*withHull(scene, cube)).has_value());
}

TEST(ColliderBoundsTest, HasABoxForABuiltHullAndNoneForADentedOne)
{
  const auto scene = fixtures::makeScene();
  std::vector<glm::vec3> ball;
  for (int i = 0; i < 100; ++i)
  {
    const float height = 1.0f - static_cast<float>(i) / 49.5f;
    const float around = static_cast<float>(i) * 2.4f;
    const float across = std::sqrt(1.0f - height * height);
    ball.emplace_back(3.0f * across * std::cos(around), height, 2.0f * across * std::sin(around));
  }
  const auto built = buildConvexHull(ball);
  ASSERT_TRUE(built.has_value());

  ConvexHull dented = makeUnitCubeHull();
  dented.vertices[7] = glm::vec3(0.2f);

  EXPECT_TRUE(queryBounds(*withHull(scene, *built)).has_value());
  EXPECT_FALSE(queryBounds(*withHull(scene, dented)).has_value());
}
