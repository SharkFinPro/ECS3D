#include <gtest/gtest.h>

#include "TestScene.h"
#include "objects/Object.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/BoxCollider.h"
#include "objects/components/collisions/ConvexMeshCollider.h"
#include "objects/components/collisions/Terrain.h"
#include "queries/ColliderBounds.h"

#include <glm/vec3.hpp>
#include <memory>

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
