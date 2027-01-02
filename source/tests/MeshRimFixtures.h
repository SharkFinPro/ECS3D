#ifndef MESHRIMFIXTURES_H
#define MESHRIMFIXTURES_H

#include "MeshWorld.h"

#include <gtest/gtest.h>
#include <glm/vec3.hpp>
#include <memory>

namespace meshRimFixtures {
  using namespace meshWorld;

  inline void addMesh(World& world, const Geometry& geometry)
  {
    const auto object = fixtures::addObject(world.scene, "Piece");
    const auto mesh = std::make_shared<StaticMeshCollider>();
    object->addComponent(mesh);
    EXPECT_TRUE(mesh->setMesh(geometry.positions, geometry.indices));
  }

  inline Body addBox(World& world, const glm::vec3& at, const glm::vec3& half, const float yaw = 0.0f)
  {
    const auto object = fixtures::addObject(world.scene, "Box", at, half);
    fixtures::transformOf(object)->setRotation({ 0, yaw, 0 });

    return { object, physicsFixtures::addBody(object, true), fixtures::addBoxCollider(object) };
  }
}

#endif //MESHRIMFIXTURES_H
