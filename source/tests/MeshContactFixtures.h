#ifndef MESHCONTACTFIXTURES_H
#define MESHCONTACTFIXTURES_H

#include "TestPrinters.h"
#include "TestScene.h"
#include "collisions/MeshContact.h"
#include "objects/Object.h"
#include "objects/components/collisions/BoxCollider.h"
#include "objects/components/collisions/SphereCollider.h"
#include "objects/components/collisions/StaticMeshCollider.h"

#include <gtest/gtest.h>
#include <glm/trigonometric.hpp>
#include <glm/vec3.hpp>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

// A static mesh on its own, asked for its contacts with one body.
namespace meshContactFixtures {
  using Positions = std::vector<glm::vec3>;
  using Indices = std::vector<uint32_t>;

  constexpr float tolerance = 2e-3f;
  inline const glm::vec3 up(0, 1, 0);

  struct Fixture {
    fixtures::Scene scene = fixtures::makeScene();
    std::shared_ptr<StaticMeshCollider> mesh;
    std::shared_ptr<Object> ground;

    Fixture(const Positions& positions, const Indices& indices)
    {
      ground = fixtures::addObject(scene, "Ground");
      mesh = std::make_shared<StaticMeshCollider>();
      ground->addComponent(mesh);
      EXPECT_TRUE(mesh->setMesh(positions, indices));
    }

    std::shared_ptr<SphereCollider> sphere(const glm::vec3& at, const float radius = 1.0f) const
    {
      return fixtures::addSphereCollider(fixtures::addObject(scene, "Sphere", at), radius);
    }

    std::shared_ptr<BoxCollider> box(const glm::vec3& at, const glm::vec3& halfExtents = glm::vec3(1)) const
    {
      return fixtures::addBoxCollider(fixtures::addObject(scene, "Box", at, halfExtents));
    }

    [[nodiscard]] std::vector<collisions::Contact> contacts(Collider& collider,
                                                            const glm::vec3& sweep = glm::vec3(0)) const
    {
      // As the collision system does before it asks, so that a moved ground is where it now stands.
      static_cast<void>(mesh->getWorldMatrix());

      return collisions::findMeshContacts(collider, *mesh, sweep);
    }
  };

  // A flat floor of cells * cells quads, each cell units wide, centered on the origin.
  inline std::pair<Positions, Indices> grid(const uint32_t cells, const float cell)
  {
    Positions positions;
    Indices indices;
    const float half = static_cast<float>(cells) * cell * 0.5f;
    for (uint32_t z = 0; z <= cells; ++z)
    {
      for (uint32_t x = 0; x <= cells; ++x)
      {
        positions.emplace_back(static_cast<float>(x) * cell - half, 0.0f, static_cast<float>(z) * cell - half);
      }
    }
    for (uint32_t z = 0; z < cells; ++z)
    {
      for (uint32_t x = 0; x < cells; ++x)
      {
        const uint32_t i = z * (cells + 1) + x;
        const uint32_t next = i + cells + 1;
        indices.insert(indices.end(), { i, next, i + 1, i + 1, next, next + 1 });
      }
    }

    return { positions, indices };
  }

  // Two 4 by 8 slopes meeting along the z axis, each turned by degrees from flat: positive makes a valley,
  // negative a ridge.
  inline std::pair<Positions, Indices> fold(const float degrees)
  {
    const float angle = glm::radians(degrees);
    const float x = 4.0f * std::cos(angle);
    const float y = 4.0f * std::sin(angle);

    return { { { 0, 0, -4 }, { 0, 0, 4 }, { x, y, -4 }, { x, y, 4 }, { -x, y, -4 }, { -x, y, 4 } },
             { 0, 1, 2, 2, 1, 3, 1, 0, 4, 1, 4, 5 } };
  }

  inline void expectOneContact(const std::vector<collisions::Contact>& contacts, const glm::vec3& normal,
                               const float overlap, const std::string& what)
  {
    ASSERT_EQ(contacts.size(), 1u) << what;
    fixtures::expectNear("normal", contacts[0].normal(), normal, tolerance);
    EXPECT_NEAR(contacts[0].overlap(), overlap, tolerance) << what;
  }
}

#endif //MESHCONTACTFIXTURES_H
