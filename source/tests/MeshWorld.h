#ifndef MESHWORLD_H
#define MESHWORLD_H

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

#include <gtest/gtest.h>
#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <random>
#include <utility>
#include <vector>

// Meshes built a quad at a time, and a world to drop bodies on them or on box colliders of the same shape.
namespace meshWorld {
  constexpr float tick = 1.0f / 50.0f;

  enum class Shape { sphere, box, capsule, cylinder, hull };
  constexpr std::array<Shape, 5> allShapes{ Shape::sphere, Shape::box, Shape::capsule, Shape::cylinder, Shape::hull };
  constexpr std::array<const char*, 5> shapeNames{ "sphere", "box", "capsule", "cylinder", "hull" };

  [[nodiscard]] inline const char* nameOf(const Shape shape)
  {
    return shapeNames[static_cast<size_t>(shape)];
  }

  struct Geometry {
    std::vector<glm::vec3> positions;
    std::vector<uint32_t> indices;

    void quad(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const glm::vec3& d)
    {
      const auto first = static_cast<uint32_t>(positions.size());
      positions.insert(positions.end(), { a, b, c, d });
      indices.insert(indices.end(), { first, first + 1, first + 2, first, first + 2, first + 3 });
    }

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

  inline void addGridTriangles(Geometry& geometry, const uint32_t cells)
  {
    for (uint32_t z = 0; z < cells; ++z)
    {
      for (uint32_t x = 0; x < cells; ++x)
      {
        const uint32_t i = z * (cells + 1) + x;
        const uint32_t next = i + cells + 1;
        geometry.indices.insert(geometry.indices.end(), { i, next, i + 1, i + 1, next, next + 1 });
      }
    }
  }

  // A floor of cells * cells unit quads centered on the origin, its inner vertices moved about in x and z, and in y
  // by up to bump.
  [[nodiscard]] inline Geometry ground(const uint32_t cells, const float bump = 0.0f)
  {
    // std's distributions differ between standard libraries.
    std::mt19937 engine(11);
    const auto jitter = [&engine]
    {
      return -0.3f + 0.6f * static_cast<float>(engine() % 100000u) / 100000.0f;
    };
    const float half = static_cast<float>(cells) * 0.5f;

    Geometry geometry;
    for (uint32_t z = 0; z <= cells; ++z)
    {
      for (uint32_t x = 0; x <= cells; ++x)
      {
        const bool inner = x > 0 && x < cells && z > 0 && z < cells;
        const float dx = inner ? jitter() : 0.0f;
        const float dz = inner ? jitter() : 0.0f;
        const float dy = inner ? jitter() * bump / 0.3f : 0.0f;
        geometry.positions.emplace_back(static_cast<float>(x) - half + dx, dy, static_cast<float>(z) - half + dz);
      }
    }
    addGridTriangles(geometry, cells);

    return geometry;
  }

  struct Body {
    std::shared_ptr<Object> object;
    std::shared_ptr<RigidBody> body;
    std::shared_ptr<Collider> collider;

    [[nodiscard]] glm::vec3 position() const
    {
      return fixtures::transformOf(object)->getPosition();
    }
  };

  struct World {
    fixtures::Scene scene = fixtures::makeScene();
    CollisionSystem collisions;
    std::shared_ptr<Object> floor;
    std::shared_ptr<StaticMeshCollider> mesh;

    World() = default;

    explicit World(const Geometry& geometry)
    {
      floor = fixtures::addObject(scene, "Ground");
      mesh = std::make_shared<StaticMeshCollider>();
      floor->addComponent(mesh);
      EXPECT_TRUE(mesh->setMesh(geometry.positions, geometry.indices));
    }

    // The box floor the mesh floors are held to: its top is the plane y = 0.
    static World onABox(const float halfWidth)
    {
      World world;
      world.floor = fixtures::addObject(world.scene, "Floor", { 0, -1, 0 }, { halfWidth, 1, halfWidth });
      fixtures::addBoxCollider(world.floor);

      return world;
    }

    void block(const glm::vec3& center, const glm::vec3& half, const float roll = 0.0f)
    {
      const auto object = fixtures::addObject(scene, "block", center, half);
      fixtures::addBoxCollider(object);
      fixtures::transformOf(object)->setRotation({ 0, 0, roll });
    }

    // Every shape is one unit across and rests with its center at restingHeight above a flat floor.
    Body add(const Shape shape, const glm::vec3& at, const glm::vec3& turn = glm::vec3(0))
    {
      const auto object = fixtures::addObject(scene, nameOf(shape), at, glm::vec3(shape == Shape::box ||
                                                                         shape == Shape::hull ? 0.5f : 1.0f));
      fixtures::transformOf(object)->setRotation(turn);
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

      return { object, physicsFixtures::addBody(object, true), collider };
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

#endif //MESHWORLD_H
