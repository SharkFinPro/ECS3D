#include <gtest/gtest.h>

#include "ComponentRegistry.h"
#include "TestScene.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/AudioListener.h"
#include "objects/components/Camera.h"
#include "objects/components/PlayerController.h"
#include "objects/components/Transform.h"

#include <AudioListenerSelection.h>

#include <cmath>
#include <memory>
#include <optional>
#include <string>

#include <glm/vec3.hpp>

namespace {
  class AudioListenerSelectionTest : public testing::Test {
  protected:
    std::shared_ptr<Object> listenerAt(const std::string& name, const float x,
                                       const std::shared_ptr<Object>& parent = nullptr)
    {
      const auto object = parent ? fixtures::addChildObject(m_scene, name, parent)
                                 : fixtures::addObject(m_scene, name);
      fixtures::transformOf(object)->setPosition({ x, 0.0f, 0.0f });
      object->addComponent(m_scene.componentRegistry->create("AudioListener"));
      return object;
    }

    void givePlayer(const std::shared_ptr<Object>& object, const int slot)
    {
      auto controller = std::dynamic_pointer_cast<PlayerController>(
        m_scene.componentRegistry->create("PlayerController"));
      controller->setPlayerSlot(slot);
      object->addComponent(controller);
    }

    // The x position of the chosen pose, which names the listener; -1 for no pose.
    [[nodiscard]] float chosen(const std::optional<std::int32_t> slot,
                               const std::optional<AudioListenerPose>& fallback = std::nullopt) const
    {
      const auto pose = chooseAudioListener(*m_scene.objectManager, slot, fallback);
      return pose ? pose->position.x : -1.0f;
    }

    fixtures::Scene m_scene = fixtures::makeScene();
    const AudioListenerPose m_camera{ .position = { 99.0f, 0.0f, 0.0f } };
  };
}

TEST_F(AudioListenerSelectionTest, EachPlayerHearsItsOwnListenerOrAnUnownedOneOrTheFallback)
{
  EXPECT_EQ(chosen(0), -1.0f);
  EXPECT_EQ(chosen(0, m_camera), 99.0f);

  givePlayer(listenerAt("One", 1.0f), 0);
  EXPECT_EQ(chosen(0, m_camera), 1.0f);
  EXPECT_EQ(chosen(1, m_camera), 99.0f);
  EXPECT_EQ(chosen(std::nullopt, m_camera), 99.0f);

  listenerAt("Shared", 3.0f);
  EXPECT_EQ(chosen(0), 1.0f);
  EXPECT_EQ(chosen(1), 3.0f);

  givePlayer(listenerAt("Two", 2.0f), 1);
  EXPECT_EQ(chosen(0), 1.0f);
  EXPECT_EQ(chosen(1), 2.0f);

  // The nearest ancestor's player owns a listener.
  const auto outer = fixtures::addObject(m_scene, "Outer");
  givePlayer(outer, 5);
  const auto inner = fixtures::addChildObject(m_scene, "Inner", outer);
  listenerAt("Ears", 4.0f, inner);
  EXPECT_EQ(chosen(5), 4.0f);
  givePlayer(inner, 6);
  EXPECT_EQ(chosen(5), 3.0f);
  EXPECT_EQ(chosen(6), 4.0f);
}

TEST_F(AudioListenerSelectionTest, TreeOrderDecidesAndUnusableListenersAreSkipped)
{
  const auto group = fixtures::addObject(m_scene, "Group");
  const auto bare = listenerAt("Bare", 3.0f, group);
  bare->removeComponent(fixtures::transformOf(bare));
  const auto later = listenerAt("Later", 2.0f);
  const auto nested = listenerAt("Nested", 1.0f, group);
  EXPECT_EQ(chosen(0), 1.0f);

  nested->getComponent<AudioListener>(ComponentType::audioListener)->setActive(false);
  EXPECT_EQ(chosen(0), 2.0f);
}

TEST_F(AudioListenerSelectionTest, ForwardAndUpFollowTheWorldRotation)
{
  const auto parent = fixtures::addObject(m_scene, "Parent", { 0.0f, 5.0f, 0.0f });
  const auto ears = listenerAt("Ears", 0.0f, parent);
  const auto expectPose = [this](const glm::vec3& forward, const glm::vec3& up) {
    const auto pose = chooseAudioListener(*m_scene.objectManager, std::nullopt, std::nullopt);
    ASSERT_TRUE(pose);
    fixtures::expectNear(pose->position, { 0.0f, 5.0f, 0.0f });
    fixtures::expectNear(pose->forward, forward);
    fixtures::expectNear(pose->up, up);
  };
  expectPose({ 0.0f, 0.0f, -1.0f }, { 0.0f, 1.0f, 0.0f });

  fixtures::transformOf(parent)->setRotation({ 0.0f, 90.0f, 0.0f });
  fixtures::transformOf(ears)->setRotation({ 90.0f, 0.0f, 0.0f });
  expectPose({ 0.0f, 1.0f, 0.0f }, { 1.0f, 0.0f, 0.0f });
}

TEST_F(AudioListenerSelectionTest, WithACameraTheListenerFacesAsItsViewDoes)
{
  const auto ears = listenerAt("Ears", 2.0f);
  const auto camera = std::dynamic_pointer_cast<Camera>(m_scene.componentRegistry->create("Camera"));
  camera->setActive(false);
  ears->addComponent(camera);
  const auto expectFacing = [&](const glm::vec3& direction, const glm::vec3& forward, const glm::vec3& up) {
    camera->setDirection(direction);
    const auto pose = chooseAudioListener(*m_scene.objectManager, std::nullopt, std::nullopt);
    ASSERT_TRUE(pose);
    fixtures::expectNear(pose->position, { 2.0f, 0.0f, 0.0f });
    fixtures::expectNear(pose->forward, forward);
    fixtures::expectNear(pose->up, up);
  };
  const float half = std::sqrt(0.5f);
  expectFacing({ 0.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, 1.0f }, { 0.0f, 1.0f, 0.0f });
  expectFacing({ 0.0f, 1.0f, 1.0f }, { 0.0f, half, half }, { 0.0f, half, -half });
  expectFacing({ 0.0f, 1.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f });
  expectFacing({ 0.0f, -1.0f, 0.0f }, { 0.0f, -1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f });

  fixtures::transformOf(ears)->setRotation({ 0.0f, 90.0f, 0.0f });
  expectFacing({ 0.0f, 0.0f, 1.0f }, { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f });
}
