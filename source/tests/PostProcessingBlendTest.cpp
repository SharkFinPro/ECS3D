#include <gtest/gtest.h>

#include <PostProcessingBlend.h>

#include "TestScene.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/PostProcessing.h"
#include "objects/components/Transform.h"

#include <glm/ext/matrix_transform.hpp>
#include <cmath>
#include <memory>
#include <vector>

namespace {
  using Settings = postProcessingSettings::PostProcessing;
  using postProcessing::ToneMap;

  [[nodiscard]] PostEffects volume()
  {
    return { .isVolume = true, .volumeSize = { 4.0f, 2.0f, 2.0f }, .blendDistance = 4.0f, .exposureEv = 4.0f };
  }

  std::shared_ptr<Object> addComponent(const fixtures::Scene& scene, const PostEffects& effects, const glm::vec3& rotation = {})
  {
    const auto component = std::make_shared<PostProcessing>();
    component->setEffects(effects);

    const auto object = fixtures::addObject(scene, "Test");
    object->getComponent<Transform>(ComponentType::transform)->setRotation(rotation);
    object->addComponent(component);

    return object;
  }

  [[nodiscard]] fixtures::Scene sceneWith(const std::vector<PostEffects>& components,
                                          const glm::vec3& rotation = {})
  {
    auto scene = fixtures::makeScene();

    for (const auto& effects : components)
    {
      addComponent(scene, effects, rotation);
    }

    return scene;
  }

  [[nodiscard]] Settings blended(const fixtures::Scene& scene, const glm::vec3& camera, const Settings& player = {})
  {
    return blendPostProcessing(player, scene.objectManager.get(), camera);
  }
}

TEST(PostProcessingBlend, WithoutAComponentOrASceneThePlayersSettingsAreKept)
{
  const Settings player{ .taa = false, .toneMap = ToneMap::reinhard, .exposureEv = 2.0f, .bloom = true };

  EXPECT_EQ(blended(sceneWith({}), {}, player), player);
  EXPECT_EQ(blendPostProcessing(player, nullptr, {}), player);
}

TEST(PostProcessingBlend, AGlobalComponentAppliesAnywhereAndLeavesTaa)
{
  const PostEffects effects{ .toneMap = ToneMap::acesFitted, .autoExposure = true, .exposureEv = 3.0f,
                             .bloom = true, .bloomIntensity = 0.5f, .bloomThreshold = 2.0f };
  const Settings player{ .taa = false, .taaCurrentWeight = 0.3f };

  const Settings result = blended(sceneWith({ effects }), { 1000.0f, 0.0f, 0.0f }, player);

  EXPECT_EQ(result, (Settings{ .taa = false, .taaCurrentWeight = 0.3f, .toneMap = ToneMap::acesFitted,
                               .autoExposure = true, .exposureEv = 3.0f, .bloom = true, .bloomIntensity = 0.5f,
                               .bloomThreshold = 2.0f }));
}

TEST(PostProcessingBlend, AVolumeFadesSmoothlyAcrossItsBlendDistance)
{
  const auto scene = sceneWith({ volume() });
  const auto exposureAt = [&scene](const float x) { return blended(scene, { x, 0.0f, 0.0f }).exposureEv; };

  EXPECT_FLOAT_EQ(exposureAt(0.0f), 4.0f);
  EXPECT_FLOAT_EQ(exposureAt(2.0f), 4.0f);
  EXPECT_FLOAT_EQ(exposureAt(4.0f), 2.0f);
  EXPECT_FLOAT_EQ(exposureAt(6.0f), 0.0f);
  EXPECT_FLOAT_EQ(exposureAt(60.0f), 0.0f);

  // No jump anywhere, the box face and the far edge of the border included.
  float previous = exposureAt(0.0f);
  for (int step = 1; step <= 800; ++step)
  {
    const float current = exposureAt(static_cast<float>(step) * 0.01f);
    EXPECT_LT(std::abs(current - previous), 0.02f);
    previous = current;
  }
}

TEST(PostProcessingBlend, TheBoxTurnsWithItsObjectAndAZeroBlendDistanceIsAHardEdge)
{
  PostEffects effects = volume();
  effects.blendDistance = 0.0f;
  const glm::vec3 alongX{ 1.8f, 0.0f, 0.0f };
  const glm::vec3 alongY{ 0.0f, 1.8f, 0.0f };

  const auto straight = sceneWith({ effects });
  EXPECT_FLOAT_EQ(blended(straight, alongX).exposureEv, 4.0f);
  EXPECT_FLOAT_EQ(blended(straight, { 2.01f, 0.0f, 0.0f }).exposureEv, 0.0f);
  EXPECT_FLOAT_EQ(blended(straight, alongY).exposureEv, 0.0f);

  const auto turned = sceneWith({ effects }, { 0.0f, 0.0f, 90.0f });
  EXPECT_FLOAT_EQ(blended(turned, alongX).exposureEv, 0.0f);
  EXPECT_FLOAT_EQ(blended(turned, alongY).exposureEv, 4.0f);
}

TEST(PostProcessingBlend, OverlappingVolumesApplyByPriorityWhateverTheirOrder)
{
  PostEffects low = volume();
  low.toneMap = ToneMap::reinhard;

  PostEffects high = volume();
  high.priority = 1;
  high.exposureEv = -2.0f;
  high.toneMap = ToneMap::acesFitted;

  // Halfway through both borders: 0 -> 2 under the low one, then halfway from there to -2.
  const glm::vec3 halfway{ 4.0f, 0.0f, 0.0f };
  const Settings result = blended(sceneWith({ low, high }), halfway);

  EXPECT_FLOAT_EQ(result.exposureEv, 0.0f);
  EXPECT_EQ(result.toneMap, ToneMap::acesFitted);
  EXPECT_EQ(blended(sceneWith({ high, low }), halfway), result);
}

TEST(PostProcessingBlend, EqualPrioritiesApplyInTreeOrder)
{
  const auto scene = fixtures::makeScene();
  const auto first = addComponent(scene, { .exposureEv = 1.0f });
  const auto second = addComponent(scene, { .exposureEv = 2.0f });
  EXPECT_FLOAT_EQ(blended(scene, {}).exposureEv, 2.0f);

  // To the end of the root list, then a child after its parent.
  scene.objectManager->moveObject(first, nullptr, false);
  EXPECT_FLOAT_EQ(blended(scene, {}).exposureEv, 1.0f);

  scene.objectManager->moveObject(second, first, false);
  EXPECT_FLOAT_EQ(blended(scene, {}).exposureEv, 2.0f);
}

TEST(PostProcessingBlend, AComponentDeepInTheTreeAmongObjectsWithoutOneApplies)
{
  const auto scene = fixtures::makeScene();
  const Settings player{ .exposureEv = 0.5f };

  fixtures::addObject(scene, "Before");
  const auto parent = fixtures::addObject(scene, "Parent");
  const auto child = fixtures::addChildObject(scene, "Child", parent);
  fixtures::addObject(scene, "After");
  EXPECT_EQ(blended(scene, {}, player), player);

  const auto deep = std::make_shared<PostProcessing>();
  deep->setEffects({ .exposureEv = 3.0f });
  child->addComponent(deep);
  const auto last = addComponent(scene, { .exposureEv = 5.0f });
  EXPECT_FLOAT_EQ(blended(scene, {}, player).exposureEv, 5.0f);

  scene.objectManager->removeObject(last);
  scene.objectManager->deleteObjectsMarkedForDeletion();
  EXPECT_FLOAT_EQ(blended(scene, {}, player).exposureEv, 3.0f);

  child->removeComponent(deep);
  EXPECT_EQ(blended(scene, {}, player), player);
}

TEST(PostProcessingBlend, TheBoxFollowsTheWorldScaleAndTheBorderDoesNot)
{
  const auto scene = fixtures::makeScene();
  const auto parent = fixtures::addObject(scene, "Parent", glm::vec3(0.0f), { 2.0f, 1.0f, 1.0f });
  const auto child = addComponent(scene, volume());
  child->getComponent<Transform>(ComponentType::transform)->setScale({ -1.0f, 1.0f, 1.0f });
  scene.objectManager->moveObject(child, parent, false);

  EXPECT_FLOAT_EQ(blended(scene, { 4.0f, 0.0f, 0.0f }).exposureEv, 4.0f);
  EXPECT_FLOAT_EQ(blended(scene, { 6.0f, 0.0f, 0.0f }).exposureEv, 2.0f);
}

TEST(PostProcessingBlend, ASideWithoutBloomHasNoSayInTheThreshold)
{
  const auto fadingIn = sceneWith({ { .isVolume = true, .volumeSize = glm::vec3(2.0f), .blendDistance = 4.0f,
                                      .bloom = true, .bloomThreshold = 5.0f } });
  const auto fadingOut = sceneWith({ { .isVolume = true, .volumeSize = glm::vec3(2.0f), .blendDistance = 4.0f,
                                       .bloomThreshold = 5.0f } });
  const Settings blooming{ .bloom = true, .bloomThreshold = 2.0f };
  const glm::vec3 halfway{ 3.0f, 0.0f, 0.0f };

  EXPECT_FLOAT_EQ(blended(fadingIn, halfway, { .bloomThreshold = 2.0f }).bloomThreshold, 5.0f);
  EXPECT_FLOAT_EQ(blended(fadingIn, halfway, { .bloom = true, .bloomIntensity = 0.0f }).bloomThreshold, 5.0f);
  EXPECT_FLOAT_EQ(blended(fadingOut, halfway, blooming).bloomThreshold, 2.0f);
  EXPECT_FLOAT_EQ(blended(fadingIn, halfway, blooming).bloomThreshold, 3.5f);
}

TEST(PostProcessingBlend, ADisabledBloomCountsAsNoIntensityAndTheChoicesSwitchHalfway)
{
  PostEffects effects = volume();
  effects.bloom = false;
  effects.bloomIntensity = 0.9f;
  effects.toneMap = ToneMap::reinhard;
  effects.autoExposure = true;

  const auto scene = sceneWith({ effects });
  const Settings player{ .bloom = true, .bloomIntensity = 0.8f };

  const Settings nearer = blended(scene, { 3.9f, 0.0f, 0.0f }, player);
  const Settings farther = blended(scene, { 4.1f, 0.0f, 0.0f }, player);

  EXPECT_EQ(nearer.toneMap, ToneMap::reinhard);
  EXPECT_TRUE(nearer.autoExposure);
  EXPECT_EQ(farther.toneMap, ToneMap::clamp);
  EXPECT_FALSE(farther.autoExposure);
  EXPECT_FLOAT_EQ(blended(scene, { 4.0f, 0.0f, 0.0f }, player).bloomIntensity, 0.4f);

  const Settings inside = blended(scene, {}, player);
  EXPECT_FALSE(inside.bloom);
  EXPECT_TRUE(blended(scene, { 4.0f, 0.0f, 0.0f }, player).bloom);
}

TEST(PostProcessingBlend, TheCameraPositionComesFromItsViewMatrix)
{
  const glm::vec3 eye{ 1.0f, 2.0f, 3.0f };
  const glm::vec3 position = cameraPositionOf(glm::lookAtRH(eye, glm::vec3(0.0f), glm::vec3(0.0f, 1.0f, 0.0f)));

  EXPECT_NEAR(position.x, eye.x, 1e-5f);
  EXPECT_NEAR(position.y, eye.y, 1e-5f);
  EXPECT_NEAR(position.z, eye.z, 1e-5f);
}
