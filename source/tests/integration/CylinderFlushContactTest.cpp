#include "CollisionSystem.h"
#include "PhysicsSystem.h"
#include "PhysicsTestHelpers.h"
#include "TestScene.h"
#include "collisions/NarrowPhase.h"
#include "objects/Object.h"
#include "objects/components/RigidBody.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/BoxCollider.h"
#include "objects/components/collisions/ConvexHull.h"
#include "objects/components/collisions/ConvexMeshCollider.h"
#include "objects/components/collisions/CylinderCollider.h"
#include <gtest/gtest.h>

#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/trigonometric.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <random>
#include <utility>
#include <vector>

namespace {
  struct Draw {
    std::mt19937 engine;

    float between(const float low, const float high)
    {
      return low + (high - low) * (static_cast<float>(engine() >> 8) * (1.0f / 16777216.0f));
    }

    glm::vec3 vector(const float low, const float high)
    {
      const float x = between(low, high);
      const float y = between(low, high);
      const float z = between(low, high);
      return { x, y, z };
    }
  };

  constexpr float radius = 1.0f;
  constexpr float height = 0.1f;
  constexpr float sunk = 0.005f;

  glm::vec3 upOf(const glm::vec3& rotation)
  {
    return glm::quat(glm::radians(rotation)) * glm::vec3(0, 1, 0);
  }

  // A slab under the cylinder, as deep as it is tall where it is not a box, its top face through the origin.
  std::shared_ptr<Collider> addSupport(const fixtures::Scene& scene, const ColliderType type,
                                       std::shared_ptr<Object>& object)
  {
    if (type == ColliderType::cylinderCollider)
    {
      object = fixtures::addObject(scene, "support");

      return fixtures::addCylinderCollider(object, 3.0f, 1.0f);
    }

    object = fixtures::addObject(scene, "support", { 0, 0, 0 }, { 3, 0.5f, 3 });
    if (type == ColliderType::boxCollider)
    {
      return fixtures::addBoxCollider(object);
    }

    auto hull = std::make_shared<ConvexMeshCollider>();
    object->addComponent(hull);
    std::vector<glm::vec3> corners;
    for (int i = 0; i < 8; ++i)
    {
      corners.emplace_back((i & 1) != 0 ? 1.0f : -1.0f, (i & 2) != 0 ? 1.0f : -1.0f, (i & 4) != 0 ? 1.0f : -1.0f);
    }
    EXPECT_TRUE(hull->setHull(*buildConvexHull(corners)));

    return hull;
  }

  float outsideOf(const CylinderSupport& shape, const glm::vec3& point)
  {
    const glm::dvec3 axis = glm::normalize(glm::dvec3(shape.axis));
    const glm::dvec3 from = glm::dvec3(point) - glm::dvec3(shape.center);
    const double along = glm::dot(from, axis);

    return static_cast<float>(std::max(std::abs(along) - shape.halfHeight,
                                       glm::length(from - along * axis) - shape.radius));
  }

  struct Faults {
    int contacts = 0;
    int fewPoints = 0;
    int offTheCylinder = 0;
  };

  // A cylinder pressed flush into a turned support, leaning off it by up to tilt degrees.
  Faults faultsAt(const ColliderType type, const float tilt)
  {
    const auto scene = fixtures::makeScene();
    std::shared_ptr<Object> ground;
    const auto support = addSupport(scene, type, ground);
    const auto object = fixtures::addObject(scene, "cylinder");
    const auto cylinder = fixtures::addCylinderCollider(object, radius, height);
    Draw draw{ std::mt19937(11u) };
    Faults faults;
    for (int i = 0; i < 1500; ++i)
    {
      const glm::vec3 rotation = draw.vector(-180, 180);
      const glm::vec3 lean = draw.vector(-tilt, tilt);
      const glm::vec3 up = upOf(rotation);
      fixtures::transformOf(ground)->setRotation(rotation);
      fixtures::transformOf(ground)->setPosition(up * -0.5f);
      fixtures::transformOf(object)->setRotation(rotation + lean);
      fixtures::transformOf(object)->setPosition(up * (height * 0.5f - sunk));
      support->getBoundingBox();
      cylinder->getBoundingBox();

      const auto contact = collisions::findContact(*cylinder, *support);
      if (!contact)
      {
        continue;
      }
      ++faults.contacts;
      faults.fewPoints += contact->pointCount < 3 ? 1 : 0;
      const auto& shape = cylinder->getWorldSupport();
      // A point sits on either surface, so it can be off the cylinder by as much as the two overlap.
      const float reachedBy = 0.02f + contact->overlap();
      const bool off = std::ranges::any_of(contact->contactPoints(), [&](const glm::vec3& point)
      {
        return outsideOf(shape, point) > reachedBy;
      });
      faults.offTheCylinder += off ? 1 : 0;
    }

    return faults;
  }

  void expectFourPointFlushContacts(const ColliderType type)
  {
    for (const float tilt : { 0.0f, 1e-5f, 1e-4f, 1e-2f, 1.0f })
    {
      SCOPED_TRACE(tilt);
      const Faults faults = faultsAt(type, tilt);
      // A degree of lean lifts one side of the rim clear, further than it is sunk.
      EXPECT_GT(faults.contacts, 1400);
      if (tilt < 0.5f)
      {
        EXPECT_EQ(faults.fewPoints, 0);
      }
      EXPECT_EQ(faults.offTheCylinder, 0);
    }
  }

  // The fastest a disc dropped flat onto a turned floor comes to turn.
  float spinOnLanding(const glm::vec3& rotation, const float discRadius, const float discHeight)
  {
    const auto scene = fixtures::makeScene();
    const glm::vec3 up = upOf(rotation);
    const auto ground = fixtures::addObject(scene, "floor", up * -0.5f, { 10, 0.5f, 10 });
    fixtures::addBoxCollider(ground);
    fixtures::transformOf(ground)->setRotation(rotation);
    const auto disc = fixtures::addObject(scene, "disc", up * (discHeight * 0.5f + 0.01f));
    fixtures::addCylinderCollider(disc, discRadius, discHeight);
    fixtures::transformOf(disc)->setRotation(rotation);
    const auto body = physicsFixtures::addBody(disc, false);

    CollisionSystem collisions;
    constexpr float tick = 1.0f / 50.0f;
    collisions.fixedUpdate(*scene.objectManager, tick);
    body->setVelocity(-up);
    float fastest = 0.0f;
    for (int i = 0; i < 10; ++i)
    {
      PhysicsSystem::fixedUpdate(*scene.objectManager, tick);
      collisions.fixedUpdate(*scene.objectManager, tick);
      fastest = std::max(fastest, glm::length(body->getAngularVelocity()));
    }
    EXPECT_GT(glm::dot(body->getVelocity(), up), -0.5f);

    return fastest;
  }
}

TEST(CylinderFlushContact, ACylinderFlatOnATurnedBoxTouchesAtPointsOnItself)
{
  expectFourPointFlushContacts(ColliderType::boxCollider);
}

TEST(CylinderFlushContact, ACylinderFlatOnATurnedHullTouchesAtPointsOnItself)
{
  expectFourPointFlushContacts(ColliderType::convexMeshCollider);
}

TEST(CylinderFlushContact, ACylinderFlatOnATurnedCylinderTouchesAtPointsOnItself)
{
  expectFourPointFlushContacts(ColliderType::cylinderCollider);
}

TEST(CylinderFlushContact, ADiscLandingFlatOnATurnedFloorDoesNotStartToSpin)
{
  for (const auto& [discRadius, discHeight] : { std::pair{ 0.5f, 1.0f }, std::pair{ 1.0f, 0.1f },
                                                std::pair{ 5.0f, 0.2f } })
  {
    SCOPED_TRACE(discRadius);
    Draw draw{ std::mt19937(5u) };
    int spun = 0;
    for (int i = 0; i < 100; ++i)
    {
      spun += spinOnLanding(draw.vector(-180, 180), discRadius, discHeight) > 1.0f ? 1 : 0;
    }

    EXPECT_EQ(spun, 0);
  }
}
