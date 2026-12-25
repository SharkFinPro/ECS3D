#include <gtest/gtest.h>

#include "CollisionSystem.h"
#include "PhysicsPlaygroundTestHelpers.h"
#include "PhysicsSystem.h"
#include "TemplateTestHelpers.h"
#include "TestScene.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/Component.h"
#include "objects/components/RigidBody.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/Collider.h"
#include "scenes/SceneAsset.h"
#include "scenes/SceneManager.h"

#include <glm/vec3.hpp>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>
#include <vector>

using namespace templateTest;
using namespace playgroundtest;

namespace
{
  // Mirrors the Grip constant in PlayerScript.cs.
  constexpr float playerGrip = 0.1f;

  void walkPlayer(const ObjectManager& objectManager, const std::shared_ptr<Object>& player, const glm::vec3& heading,
                  const float topSpeed, const int ticks)
  {
    const auto body = player->getComponent<RigidBody>(ComponentType::rigidBody);
    CollisionSystem collisionSystem;
    for (int i = 0; i < ticks; ++i)
    {
      const auto velocity = body->getVelocity() / (PhysicsSystem::unitsPerMeter * dt);
      const auto steer = (heading * topSpeed - glm::vec3(velocity.x, 0.0f, velocity.z)) * playerGrip;
      body->addPendingForce(steer, fixtures::positionOf(player), ForceMode::velocityChange);
      body->setAngularVelocity(glm::vec3(0.0f));
      PhysicsSystem::fixedUpdate(objectManager, dt);
      collisionSystem.fixedUpdate(objectManager, dt);
    }
  }
}

TEST(PhysicsPlaygroundSamplePyramid, WalkingThePlayerIntoThePyramidShovesItsCubesWithoutSinkingAny)
{
  LoadedTemplate loaded(sampleFolder);
  ASSERT_TRUE(loaded.loaded);
  keepOnlyStations(*loaded.sceneManager.getCurrentScene()->getObjectManager(), { "Station: Pyramid" });
  const auto& objectManager = *loaded.sceneManager.getCurrentScene()->getObjectManager();

  const auto player = objectNamedExactly(objectManager, "Player 0");
  ASSERT_NE(player, nullptr);
  const auto topSpeed = scriptField(only("Player 0"), "PlayerScript", "m_topSpeed").get<float>();
  ASSERT_GT(topSpeed, 0.0f);

  // In front of the pyramid on its center line (station root at z -26), a couple of units clear of the cubes.
  fixtures::transformOf(player)->setPosition({ 0.4f, 1.05f, -21.0f });

  std::vector<std::shared_ptr<Object>> cubes;
  std::vector<float> startHeights;
  std::vector<glm::vec3> starts;
  for (const auto& object : objectManager.getAllObjects())
  {
    if (object->getName() == "Pyramid Cube")
    {
      cubes.push_back(object);
      startHeights.push_back(fixtures::positionOf(object).y);
      starts.push_back(fixtures::positionOf(object));
    }
  }
  ASSERT_EQ(cubes.size(), 30u);
  const auto topIndex = static_cast<std::size_t>(std::ranges::max_element(startHeights) - startHeights.begin());
  ASSERT_NEAR(startHeights[topIndex], 3.55f, 1e-4f);

  // Positive control: left alone, every cube stays where it started.
  constexpr int idleTicks = 30;
  constexpr int walkTicks = 70;
  constexpr int settleTicks = 30;
  walkPlayer(objectManager, player, glm::vec3(0.0f), topSpeed, idleTicks);
  for (std::size_t i = 0; i < cubes.size(); ++i)
  {
    SCOPED_TRACE(i);
    const auto idle = fixtures::positionOf(cubes[i]);
    ASSERT_TRUE(std::isfinite(idle.x) && std::isfinite(idle.y) && std::isfinite(idle.z));
    ASSERT_NEAR(idle.y, startHeights[i], 0.1f);
  }

  walkPlayer(objectManager, player, { 0.0f, 0.0f, -1.0f }, topSpeed, walkTicks);
  walkPlayer(objectManager, player, glm::vec3(0.0f), topSpeed, settleTicks);

  // A cube the player shoves along can reach the Ground's edge and fall off the world, which platform rounding
  // decides one run at a time. Only a cube still over the Ground, a unit clear of its edge, has to be on it: one
  // there below the floor went through it.
  const auto ground = objectNamedExactly(objectManager, "Ground");
  ASSERT_NE(ground, nullptr);
  const auto& groundBounds = ground->getComponent<Collider>(ComponentType::collider)->getBoundingBox();
  const auto overGround = [&groundBounds](const glm::vec3& position) {
    constexpr float edgeMargin = 1.0f;
    return position.x > groundBounds.minX + edgeMargin && position.x < groundBounds.maxX - edgeMargin &&
           position.z > groundBounds.minZ + edgeMargin && position.z < groundBounds.maxZ - edgeMargin;
  };

  // The pyramid weighs seven times what the player does and its cubes grip each other and the pad, so a walk into
  // it does not bring it down: the cubes in the player's way are driven back into it, and none is pushed into the
  // floor.
  int shoved = 0;
  for (std::size_t i = 0; i < cubes.size(); ++i)
  {
    const auto position = fixtures::positionOf(cubes[i]);
    SCOPED_TRACE(i);
    EXPECT_TRUE(std::isfinite(position.x) && std::isfinite(position.y) && std::isfinite(position.z));
    if (overGround(position))
    {
      EXPECT_GT(position.y, 0.0f);
    }
    shoved += glm::distance(glm::vec2(position.x, position.z), glm::vec2(starts[i].x, starts[i].z)) > 0.05f ? 1 : 0;
  }
  EXPECT_GE(shoved, 2);
}
