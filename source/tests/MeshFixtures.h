#ifndef MESHFIXTURES_H
#define MESHFIXTURES_H

#include "CollisionSystem.h"
#include "MeshGeometry.h"
#include "PhysicsSystem.h"
#include "PhysicsTestHelpers.h"
#include "TestScene.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/RigidBody.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/BoxCollider.h"
#include "objects/components/collisions/CapsuleCollider.h"
#include "objects/components/collisions/ConvexHull.h"
#include "objects/components/collisions/ConvexMeshCollider.h"
#include "objects/components/collisions/CylinderCollider.h"
#include "objects/components/collisions/SphereCollider.h"
#include "objects/components/collisions/StaticMeshCollider.h"

#include <gtest/gtest.h>
#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <array>
#include <cstdint>
#include <memory>
#include <random>
#include <utility>
#include <vector>

// Bodies of every shape, and a world to set them on a mesh.
namespace meshFixtures {
  constexpr float tick = 1.0f / 50.0f;

  enum class Shape { sphere, box, capsule, cylinder, disc, rod, pyramid, wedge, lopsided };
  constexpr std::array<const char*, 9> shapeNames{ "sphere", "box",     "capsule", "cylinder", "disc",
                                                   "rod",    "pyramid", "wedge",   "lopsided" };
  constexpr std::array allShapes{ Shape::sphere, Shape::box, Shape::capsule, Shape::cylinder, Shape::disc,
                                  Shape::rod, Shape::pyramid, Shape::wedge, Shape::lopsided };

  // The corners of the shapes that are hulls.
  [[nodiscard]] inline std::vector<glm::vec3> hullPoints(const Shape shape)
  {
    switch (shape)
    {
      case Shape::pyramid:
        return { { -0.5f, 0, -0.5f }, { 0.5f, 0, -0.5f }, { 0.5f, 0, 0.5f }, { -0.5f, 0, 0.5f }, { 0, 0.7f, 0 } };
      case Shape::wedge:
        return { { -0.6f, 0, -0.4f }, { 0.6f, 0, -0.4f }, { -0.6f, 0.5f, -0.4f },
                 { -0.6f, 0, 0.4f },  { 0.6f, 0, 0.4f },  { -0.6f, 0.5f, 0.4f } };
      default:
        // The middle of its bounding box is outside it.
        return { { 0, 0, 0 }, { -1, 0, 0 }, { 0, -1, 0 }, { 0, 0, -1 } };
    }
  }

  [[nodiscard]] inline std::shared_ptr<Collider> addShape(const std::shared_ptr<Object>& object, const Shape shape)
  {
    switch (shape)
    {
      case Shape::sphere:
        return fixtures::addSphereCollider(object, 0.5f);
      case Shape::box:
        fixtures::transformOf(object)->setScale(glm::vec3(0.5f));
        return fixtures::addBoxCollider(object);
      case Shape::capsule:
        return fixtures::addCapsuleCollider(object, 0.5f, 2.0f);
      case Shape::cylinder:
        return fixtures::addCylinderCollider(object, 0.5f, 1.0f);
      case Shape::disc:
        return fixtures::addCylinderCollider(object, 0.5f, 0.1f);
      case Shape::rod:
        return fixtures::addCapsuleCollider(object, 0.1f, 2.0f);
      case Shape::pyramid:
      case Shape::wedge:
      case Shape::lopsided:
        break;
    }

    auto collider = std::make_shared<ConvexMeshCollider>();
    object->addComponent(collider);
    EXPECT_TRUE(collider->setHull(*buildConvexHull(hullPoints(shape))));

    return collider;
  }

  struct Body {
    std::shared_ptr<Object> object;
    std::shared_ptr<RigidBody> body;
    std::shared_ptr<Collider> collider;

    [[nodiscard]] glm::vec3 position() const
    {
      return fixtures::transformOf(object)->getPosition();
    }

    // How far the body's middle is from its origin, which is at its own middle but for the hulls.
    [[nodiscard]] glm::vec3 middle() const
    {
      if (const auto hull = std::dynamic_pointer_cast<ConvexMeshCollider>(collider))
      {
        const auto& corners = hull->getWorldVertices();
        glm::vec3 sum(0);
        for (const auto& corner : corners)
        {
          sum += corner;
        }

        return sum / static_cast<float>(corners.size());
      }

      return position();
    }
  };

  struct World {
    fixtures::Scene scene = fixtures::makeScene();
    CollisionSystem collisions;
    std::shared_ptr<StaticMeshCollider> mesh;

    World() = default;

    explicit World(const Geometry& geometry)
    {
      const auto ground = fixtures::addObject(scene, "Ground");
      mesh = std::make_shared<StaticMeshCollider>();
      ground->addComponent(mesh);
      EXPECT_TRUE(mesh->setMesh(geometry.positions, geometry.indices));
    }

    Body add(const Shape shape, const glm::vec3& at, const glm::vec3& turn = glm::vec3(0), const bool gravity = true)
    {
      const auto object = fixtures::addObject(scene, "body", at);
      fixtures::transformOf(object)->setRotation(turn);
      const auto collider = addShape(object, shape);

      return { object, physicsFixtures::addBody(object, gravity), collider };
    }

    void step()
    {
      PhysicsSystem::fixedUpdate(*scene.objectManager, tick);
      collisions.fixedUpdate(*scene.objectManager, tick);
    }

    void run(const int ticks)
    {
      for (int i = 0; i < ticks; ++i)
      {
        step();
      }
    }
  };
}

#endif //MESHFIXTURES_H
