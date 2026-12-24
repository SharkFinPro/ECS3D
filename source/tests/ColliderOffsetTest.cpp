#include <gtest/gtest.h>

#include "TestScene.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/BoxCollider.h"
#include "objects/components/collisions/CapsuleCollider.h"
#include "objects/components/collisions/Collider.h"
#include "objects/components/collisions/ConvexMeshCollider.h"
#include "objects/components/collisions/CylinderCollider.h"
#include "objects/components/collisions/SphereCollider.h"

#include <glm/vec3.hpp>
#include <memory>
#include <string>

namespace {
  using fixtures::expectNear;
  using fixtures::transformOf;

  constexpr float tolerance = 1e-3f;
  const glm::vec3 offset{ 5.0f, 0.0f, 0.0f };

  struct ColliderKind {
    std::string name;
    std::shared_ptr<Collider> (*make)();
  };

  template <typename Shape>
  std::shared_ptr<Collider> makeOffset()
  {
    auto collider = std::make_shared<Shape>();
    collider->setPosition(offset);

    return collider;
  }

  // Every shape here is symmetric about its center, so the center shows up in the bounds and in the two
  // opposite support points as well as in getPosition. RenderSystem draws the box, sphere and hull gizmos at
  // getPosition and the round ones from the same world shape the support points read.
  void expectCenter(Collider& collider, const glm::vec3& center)
  {
    expectNear("getPosition", collider.getPosition(), center, tolerance);

    const auto& bounds = collider.getBoundingBox();
    expectNear("bounds", glm::vec3(bounds.minX + bounds.maxX, bounds.minY + bounds.maxY,
                                   bounds.minZ + bounds.maxZ) * 0.5f, center, tolerance);

    const glm::vec3 direction(0.3f, 0.5f, 0.7f);
    expectNear("support", (collider.findFurthestPoint(direction) + collider.findFurthestPoint(-direction)) * 0.5f,
               center, tolerance);
  }

  class ColliderOffset : public testing::TestWithParam<ColliderKind> {
  protected:
    void SetUp() override
    {
      m_object = fixtures::addObject(m_scene, "Object", { 1, 2, 3 });
      m_collider = GetParam().make();
      m_object->addComponent(m_collider);

      // Warms every cache, so each change below also has to invalidate it.
      expectCenter(*m_collider, { 6, 2, 3 });
    }

    fixtures::Scene m_scene = fixtures::makeScene();
    std::shared_ptr<Object> m_object;
    std::shared_ptr<Collider> m_collider;
  };
}

TEST_P(ColliderOffset, TurnsWithTheObject)
{
  transformOf(m_object)->setRotation({ 0, 90, 0 });

  expectCenter(*m_collider, { 1, 2, -2 });
}

TEST_P(ColliderOffset, ScalesWithTheObject)
{
  transformOf(m_object)->setScale(glm::vec3(3));

  expectCenter(*m_collider, { 16, 2, 3 });
}

TEST_P(ColliderOffset, ScalesAndThenTurns)
{
  transformOf(m_object)->setScale(glm::vec3(3));
  transformOf(m_object)->setRotation({ 0, 90, 0 });

  expectCenter(*m_collider, { 1, 2, -12 });
}

TEST_P(ColliderOffset, FollowsARotatedAndScaledParent)
{
  const auto parent = fixtures::addObject(m_scene, "Parent", { 1, 2, 3 }, glm::vec3(2));
  transformOf(parent)->setRotation({ 0, 90, 0 });

  const auto child = fixtures::addChildObject(m_scene, "Child", parent);
  transformOf(child)->setPosition({ 1, 0, 0 });
  transformOf(child)->setRotation({ 0, 0, 90 });
  transformOf(child)->setScale(glm::vec3(3));
  const auto collider = GetParam().make();
  child->addComponent(collider);

  // The child sits at (1, 2, 1). The offset is scaled to (30, 0, 0), turned about z to +y, and the parent's
  // turn about y leaves that alone.
  expectCenter(*collider, { 1, 32, 1 });
}

INSTANTIATE_TEST_SUITE_P(
  Shapes, ColliderOffset,
  testing::Values(ColliderKind{ "Box", &makeOffset<BoxCollider> },
                  ColliderKind{ "Sphere", &makeOffset<SphereCollider> },
                  ColliderKind{ "Capsule", &makeOffset<CapsuleCollider> },
                  ColliderKind{ "Cylinder", &makeOffset<CylinderCollider> },
                  ColliderKind{ "ConvexMesh", &makeOffset<ConvexMeshCollider> }),
  [](const testing::TestParamInfo<ColliderKind>& kind) { return kind.param.name; });
