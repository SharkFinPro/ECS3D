#include <gtest/gtest.h>

#include "CylinderGizmo.h"
#include "TestPrinters.h"
#include "TestScene.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/CylinderCollider.h"

#include <glm/vec3.hpp>

namespace {
  constexpr float tolerance = 1e-4f;
}

TEST(CylinderGizmo, ADefaultCylinderIsCenteredAndSizedByItsRadiusAndHalfHeight)
{
  fixtures::Scene scene;
  const auto object = fixtures::addObject(scene, "Cylinder", { 1, 2, 3 });
  const auto cylinder = fixtures::addCylinderCollider(object, 0.5f, 1.0f);

  const auto layout = layoutCylinderGizmo(cylinder->getWorldSupport());

  fixtures::expectNear("position", layout.position, { 1, 2, 3 }, tolerance);
  fixtures::expectNear("scale", layout.scale, { 0.5f, 0.5f, 0.5f }, tolerance);
}

TEST(CylinderGizmo, AScaledObjectScalesRadiusWithItsWidestHorizontalAxisAndHalfHeightWithY)
{
  fixtures::Scene scene;
  const auto object = fixtures::addObject(scene, "Cylinder", { 5, 1, 0 }, { 2, 3, 2 });
  const auto cylinder = fixtures::addCylinderCollider(object, 0.5f, 2.0f);

  const auto layout = layoutCylinderGizmo(cylinder->getWorldSupport());

  // World radius 1 and world half height 3 (the local full height 2 times the y scale 3, halved).
  fixtures::expectNear("position", layout.position, { 5, 1, 0 }, tolerance);
  fixtures::expectNear("scale", layout.scale, { 1.0f, 3.0f, 1.0f }, tolerance);
}

TEST(CylinderGizmo, AnOffsetColliderOnARotatedObjectIsPlacedAtItsWorldCenter)
{
  fixtures::Scene scene;
  const auto object = fixtures::addObject(scene, "Cylinder", { 5, 0, 0 });
  fixtures::transformOf(object)->setRotation({ 0, 0, 90 });
  const auto cylinder = fixtures::addCylinderCollider(object, 0.25f, 4.0f);
  cylinder->setPosition({ 0, 2, 0 });

  const auto layout = layoutCylinderGizmo(cylinder->getWorldSupport());

  // A parentless object's rotation turns the axis but not the collider's offset, which stays on the world axes.
  fixtures::expectNear("position", layout.position, { 5, 2, 0 }, tolerance);
  fixtures::expectNear("scale", layout.scale, { 0.25f, 2.0f, 0.25f }, tolerance);
}
