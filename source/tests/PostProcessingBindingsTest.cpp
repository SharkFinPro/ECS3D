#include <gtest/gtest.h>

#include "TestScene.h"
#include "bindings/BindingContext.h"
#include "bindings/PostProcessingBindings.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/PostProcessing.h"

#include <NewUuid.h>
#include <Protocol.h>
#include <Replication.h>
#include <StructuralChanges.h>
#include <nlohmann/json.hpp>
#include <limits>
#include <memory>
#include <string>
#include <uuid.h>
#include <vector>

namespace {
  class PostProcessingBindingsTest : public testing::Test {
  protected:
    void SetUp() override
    {
      m_scene = fixtures::makeScene();
      m_object = fixtures::addObject(m_scene, "Mood");
      m_component = std::make_shared<PostProcessing>();
      m_object->addComponent(m_component);

      BindingContext::setObjectManager(m_scene.objectManager.get());
      m_bindings = PostProcessingBindingsProvider::getBindings();
      m_id = uuids::to_string(m_object->getUUID());
    }

    void TearDown() override
    {
      BindingContext::setObjectManager(nullptr);
      static_cast<void>(BindingContext::takeComponentEdits());
    }

    // Every field differs from the default and is inside its limit.
    void setEveryField() const
    {
      const char* id = m_id.c_str();
      m_bindings.setIsVolume(id, true);
      m_bindings.setVolumeSize(id, 2.0f, 3.0f, 4.0f);
      m_bindings.setBlendDistance(id, 5.0f);
      m_bindings.setPriority(id, -7);
      m_bindings.setToneMap(id, static_cast<int>(postProcessing::ToneMap::acesFitted));
      m_bindings.setAutoExposure(id, true);
      m_bindings.setExposureEv(id, 1.5f);
      m_bindings.setBloom(id, true);
      m_bindings.setBloomIntensity(id, 0.25f);
      m_bindings.setBloomThreshold(id, 2.5f);
    }

    [[nodiscard]] static PostEffects everyField()
    {
      return {
        .isVolume = true,
        .volumeSize = { 2.0f, 3.0f, 4.0f },
        .blendDistance = 5.0f,
        .priority = -7,
        .toneMap = postProcessing::ToneMap::acesFitted,
        .autoExposure = true,
        .exposureEv = 1.5f,
        .bloom = true,
        .bloomIntensity = 0.25f,
        .bloomThreshold = 2.5f
      };
    }

    fixtures::Scene m_scene;
    std::shared_ptr<Object> m_object;
    std::shared_ptr<PostProcessing> m_component;
    PostProcessingBindings m_bindings{};
    std::string m_id;
  };
}

TEST_F(PostProcessingBindingsTest, EverySetterRecordsOneEditForAChangeAndNoneForTheSameValue)
{
  setEveryField();

  EXPECT_EQ(m_component->getEffects(), everyField());
  EXPECT_EQ(BindingContext::takeComponentEdits().size(), 1u);

  setEveryField();
  EXPECT_TRUE(BindingContext::takeComponentEdits().empty());

  // One at a time, since the edits of one object are recorded together.
  const char* id = m_id.c_str();
  const auto expectOneEdit = [](const char* what) {
    EXPECT_EQ(BindingContext::takeComponentEdits().size(), 1u) << what;
  };
  m_bindings.setIsVolume(id, false);
  expectOneEdit("isVolume");
  m_bindings.setVolumeSize(id, 2.0f, 3.0f, 6.0f);
  expectOneEdit("volumeSize");
  m_bindings.setBlendDistance(id, 6.0f);
  expectOneEdit("blendDistance");
  m_bindings.setPriority(id, 8);
  expectOneEdit("priority");
  m_bindings.setToneMap(id, static_cast<int>(postProcessing::ToneMap::reinhard));
  expectOneEdit("toneMap");
  m_bindings.setAutoExposure(id, false);
  expectOneEdit("autoExposure");
  m_bindings.setExposureEv(id, -1.5f);
  expectOneEdit("exposureEv");
  m_bindings.setBloom(id, false);
  expectOneEdit("bloom");
  m_bindings.setBloomIntensity(id, 0.5f);
  expectOneEdit("bloomIntensity");
  m_bindings.setBloomThreshold(id, 3.5f);
  expectOneEdit("bloomThreshold");
}

TEST_F(PostProcessingBindingsTest, EveryGetterReadsTheHeldValue)
{
  m_component->setEffects(everyField());
  const char* id = m_id.c_str();

  float x = 0.0f;
  float y = 0.0f;
  float z = 0.0f;
  m_bindings.getVolumeSize(id, &x, &y, &z);

  EXPECT_TRUE(m_bindings.getIsVolume(id));
  EXPECT_EQ(glm::vec3(x, y, z), everyField().volumeSize);
  EXPECT_EQ(m_bindings.getBlendDistance(id), 5.0f);
  EXPECT_EQ(m_bindings.getPriority(id), -7);
  EXPECT_EQ(m_bindings.getToneMap(id), static_cast<int>(postProcessing::ToneMap::acesFitted));
  EXPECT_TRUE(m_bindings.getAutoExposure(id));
  EXPECT_EQ(m_bindings.getExposureEv(id), 1.5f);
  EXPECT_TRUE(m_bindings.getBloom(id));
  EXPECT_EQ(m_bindings.getBloomIntensity(id), 0.25f);
  EXPECT_EQ(m_bindings.getBloomThreshold(id), 2.5f);
}

TEST_F(PostProcessingBindingsTest, ValuesTheComponentClampsOrRefusesRecordOnlyARealChange)
{
  const char* id = m_id.c_str();

  m_bindings.setExposureEv(id, 100.0f);
  EXPECT_EQ(m_bindings.getExposureEv(id), postProcessing::maxExposureEv);
  EXPECT_EQ(BindingContext::takeComponentEdits().size(), 1u);

  // Clamps to the held value, and a non-finite number is ignored.
  m_bindings.setExposureEv(id, 200.0f);
  m_bindings.setExposureEv(id, std::numeric_limits<float>::quiet_NaN());
  m_bindings.setVolumeSize(id, 1.0f, std::numeric_limits<float>::infinity(), 1.0f);

  EXPECT_EQ(m_component->getEffects().exposureEv, postProcessing::maxExposureEv);
  EXPECT_EQ(m_component->getEffects().volumeSize, PostEffects{}.volumeSize);
  EXPECT_TRUE(BindingContext::takeComponentEdits().empty());
}

TEST_F(PostProcessingBindingsTest, AnUnknownToneMapIsRefused)
{
  const char* id = m_id.c_str();
  m_bindings.setToneMap(id, static_cast<int>(postProcessing::ToneMap::reinhard));
  ASSERT_EQ(BindingContext::takeComponentEdits().size(), 1u);

  // 256 and 258 would cast to real tone maps.
  for (const int unknown : { -1, 4, 256, 258 })
  {
    m_bindings.setToneMap(id, unknown);
  }

  EXPECT_EQ(m_component->getEffects().toneMap, postProcessing::ToneMap::reinhard);
  EXPECT_TRUE(BindingContext::takeComponentEdits().empty());
}

TEST_F(PostProcessingBindingsTest, AMissingComponentReadsZeroAndIgnoresWrites)
{
  const auto missing = uuids::to_string(newUuid());
  const auto bare = uuids::to_string(fixtures::addObject(m_scene, "Bare")->getUUID());
  m_component->setEffects(everyField());

  EXPECT_TRUE(m_bindings.has(m_id.c_str()));
  for (const char* id : { missing.c_str(), bare.c_str(), "not-a-uuid", static_cast<const char*>(nullptr) })
  {
    EXPECT_FALSE(m_bindings.has(id));
    EXPECT_FALSE(m_bindings.getBloom(id));
    EXPECT_EQ(m_bindings.getPriority(id), 0);
    EXPECT_EQ(m_bindings.getExposureEv(id), 0.0f);
    m_bindings.setBloom(id, false);
    m_bindings.setVolumeSize(id, 1.0f, 1.0f, 1.0f);
    m_bindings.setToneMap(id, 0);
  }

  EXPECT_EQ(m_component->getEffects(), everyField());
  EXPECT_TRUE(BindingContext::takeComponentEdits().empty());
}

TEST_F(PostProcessingBindingsTest, WhatAScriptChangesWhilePlayingIsDiscardedAtStop)
{
  const auto authored = m_component->serialize();
  m_scene.objectManager->start();

  setEveryField();
  ASSERT_EQ(m_component->getEffects(), everyField());
  EXPECT_EQ(m_component->serialize(), authored);

  m_scene.objectManager->stop();

  EXPECT_EQ(m_component->getEffects(), PostEffects{});
}

// The path ServerApp takes after a tick: the recorded edit becomes an editComponent message a client applies.
TEST_F(PostProcessingBindingsTest, AScriptsChangeReachesAClientsCopy)
{
  const auto client = fixtures::makeScene();
  const auto copy = std::make_shared<Object>("Mood", m_object->getUUID());
  const auto received = std::make_shared<PostProcessing>();
  copy->addComponent(received);
  client.objectManager->addObject(copy);

  setEveryField();

  std::vector<net::Message> sent;
  replicateStructuralChanges(
    m_scene.objectManager.get(), BindingContext::takeComponentEdits, BindingContext::takeMoves,
    BindingContext::takeSpawned,
    BindingContext::takeDestroyed, BindingContext::takeStructuralComponentChanges,
    [&sent](const net::Message& message) { sent.push_back(message); },
    [](const std::vector<uuids::uuid>&, const std::vector<uuids::uuid>&) {});

  ASSERT_EQ(sent.size(), 1u);
  EXPECT_EQ(replication::applyComponentEdit(*client.objectManager, sent[0]), replication::ComponentEditResult::applied);
  EXPECT_EQ(received->getEffects(), everyField());
}
