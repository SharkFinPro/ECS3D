#include "CollisionSystem.h"
#include "PhysicsTestHelpers.h"
#include "TerrainRestingFixtures.h"
#include "TestScene.h"
#include "objects/Object.h"
#include "objects/components/RigidBody.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/Collider.h"
#include <gtest/gtest.h>
#include <glm/vec3.hpp>
#include <nlohmann/json.hpp>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
  const std::string narrowPhaseError = "narrow phase test failure";

  // Claims to be a sphere, so the narrow phase asks it for its position, which throws. The broad phase only asks for
  // support points, so nothing before the narrow phase's loops fails.
  class ThrowingCollider final : public Collider {
  public:
    ThrowingCollider()
      : Collider(ColliderType::sphereCollider, ComponentType::SubComponentType_sphereCollider)
    {}

    glm::vec3 findFurthestPoint(const glm::vec3& direction) override
    {
      return m_owner->getComponent<Transform>(ComponentType::transform)->getPosition() + direction;
    }

    [[nodiscard]] glm::vec3 getPosition() override
    {
      throw std::runtime_error(narrowPhaseError);
    }

    [[nodiscard]] nlohmann::json serialize() override { return {}; }
    void loadFromJSON(const nlohmann::json&) override {}
    void pack(net::Message&) const override {}
    void unpack(net::MessageReader&) override {}
  };

  std::shared_ptr<ThrowingCollider> addThrowingBody(const fixtures::Scene& scene, const glm::vec3& position)
  {
    const auto object = fixtures::addObject(scene, "Throwing", position);
    auto collider = std::make_shared<ThrowingCollider>();
    object->addComponent(collider);
    physicsFixtures::addBody(object, false);

    return collider;
  }

  std::string errorOf(CollisionSystem& collisions, const ObjectManager& objectManager)
  {
    try
    {
      collisions.fixedUpdate(objectManager, terrainResting::tick);
    }
    catch (const std::runtime_error& e)
    {
      return e.what();
    }

    return {};
  }

  // The throwing tick still stops the falling body on its ground, and once the thrower is out of the way the next
  // tick, with the body back where it touches, goes through and does so again.
  void expectFailureSparesTheRest(CollisionSystem& collisions, const ObjectManager& objectManager,
                                  ThrowingCollider& thrower, RigidBody& falling)
  {
    constexpr glm::vec3 fall{ 0.0f, -0.5f, 0.0f };
    const auto transform = fixtures::transformOf(falling.getOwner()->shared_from_this());
    const auto start = transform->getPosition();

    falling.setVelocity(fall);
    EXPECT_EQ(errorOf(collisions, objectManager), narrowPhaseError);
    EXPECT_NEAR(falling.getVelocity().y, 0.0f, 0.05f);

    thrower.setMask(0);
    transform->setPosition(start);
    falling.setVelocity(fall);
    EXPECT_EQ(errorOf(collisions, objectManager), "");
    EXPECT_NEAR(falling.getVelocity().y, 0.0f, 0.05f);
  }

  void runTerrainFailure(const bool trigger)
  {
    terrainResting::World world(terrainResting::flatGround());
    const auto falling = terrainResting::addBody(world, terrainResting::Shape::sphere, { 60.0f, 0.99f, 60.0f },
                                                 glm::vec3(0), 0.5f);
    const auto thrower = addThrowingBody(world.scene, { 180.0f, 0.99f, 180.0f });
    thrower->setIsTrigger(trigger);

    expectFailureSparesTheRest(world.collisions, *world.scene.objectManager, *thrower, *falling.body);
  }
}

TEST(CollisionLoopFailure, NarrowPhaseErrorReachesTheCallerAfterTheOtherPairsAreSolved)
{
  const auto scene = fixtures::makeScene();
  const auto floor = fixtures::addObject(scene, "Floor", { 0.0f, -1.0f, 0.0f }, { 10.0f, 1.0f, 10.0f });
  fixtures::addBoxCollider(floor);

  const auto box = fixtures::addObject(scene, "Box", { 0.0f, 0.99f, 0.0f });
  fixtures::addBoxCollider(box);
  const auto falling = physicsFixtures::addBody(box, true);

  const auto sphere = fixtures::addObject(scene, "Sphere", { 100.0f, 0.0f, 0.0f });
  fixtures::addSphereCollider(sphere, 1.0f);
  const auto thrower = addThrowingBody(scene, { 100.5f, 0.0f, 0.0f });

  CollisionSystem collisions;
  expectFailureSparesTheRest(collisions, *scene.objectManager, *thrower, *falling);

  // The failed tick recorded no events, so the touch it solved is still new to the first good one.
  const std::vector<CollisionPair> entered{ CollisionPair::make(floor->getUUID(), box->getUUID()) };
  EXPECT_EQ(collisions.getCollisionEnters(), entered);
}

TEST(CollisionLoopFailure, TerrainPairErrorReachesTheCallerAfterTheOtherPairsAreSolved)
{
  runTerrainFailure(false);
}

TEST(CollisionLoopFailure, TerrainTriggerPairErrorReachesTheCallerAfterTheOtherPairsAreSolved)
{
  runTerrainFailure(true);
}
