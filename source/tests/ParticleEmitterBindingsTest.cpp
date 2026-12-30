#include <gtest/gtest.h>

#include "TestScene.h"
#include "bindings/BindingContext.h"
#include "bindings/ParticleEmitterBindings.h"
#include "assets/AssetRegistry.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/ParticleEmitter.h"

#include <NewUuid.h>
#include <cmath>
#include <limits>
#include <memory>
#include <string>
#include <uuid.h>

namespace {
  class ParticleEmitterBindingsTest : public testing::Test {
  protected:
    void SetUp() override
    {
      m_scene = fixtures::makeScene();
      m_object = fixtures::addObject(m_scene, "Emitter");
      m_emitter = std::make_shared<ParticleEmitter>();
      m_object->addComponent(m_emitter);

      m_effectUUID = newUuid();
      m_textureUUID = newUuid();
      m_registry.registerAsset({ .uuid = m_effectUUID, .type = AssetType::ParticleEffect, .path = "Fire",
                                 .body = R"({"version":1,"layers":[{"name":"Flames","rate":10.0}]})" });
      m_registry.registerAsset({ m_textureUUID, AssetType::Texture, "textures/a.png", "", "", "" });
      ASSERT_NE(m_registry.getByUUIDOfType(m_effectUUID, AssetType::ParticleEffect), nullptr);

      BindingContext::setObjectManager(m_scene.objectManager.get());
      BindingContext::setAssetRegistry(&m_registry);
      m_bindings = ParticleEmitterBindingsProvider::getBindings();
    }

    void TearDown() override
    {
      BindingContext::setObjectManager(nullptr);
      BindingContext::setAssetRegistry(nullptr);
      static_cast<void>(BindingContext::takeComponentEdits());
    }

    fixtures::Scene m_scene;
    AssetRegistry m_registry;
    std::shared_ptr<Object> m_object;
    std::shared_ptr<ParticleEmitter> m_emitter;
    ParticleEmitterBindings m_bindings{};
    uuids::uuid m_effectUUID;
    uuids::uuid m_textureUUID;

    [[nodiscard]] std::string uuid() const
    {
      return uuids::to_string(m_object->getUUID());
    }

    [[nodiscard]] static std::string text(const uuids::uuid& id)
    {
      return uuids::to_string(id);
    }
  };
}

TEST_F(ParticleEmitterBindingsTest, HasIsTrueOnlyForAnObjectCarryingAnEmitter)
{
  const auto bare = fixtures::addObject(m_scene, "Bare");

  EXPECT_TRUE(m_bindings.has(uuid().c_str()));
  EXPECT_FALSE(m_bindings.has(uuids::to_string(bare->getUUID()).c_str()));
  EXPECT_FALSE(m_bindings.has("not-a-uuid"));
  EXPECT_FALSE(m_bindings.has(nullptr));
}

TEST_F(ParticleEmitterBindingsTest, GettersOnAMissingObjectFailSafely)
{
  const auto missing = text(newUuid());

  EXPECT_STREQ(m_bindings.getEffectUUID(missing.c_str()), "");
  EXPECT_FALSE(m_bindings.getPlaying(missing.c_str()));
  EXPECT_FALSE(m_bindings.getPlayOnStart(missing.c_str()));
  EXPECT_FALSE(m_bindings.getDestroyWhenFinished(missing.c_str()));
  EXPECT_EQ(m_bindings.getRestartSequence(missing.c_str()), 0u);
  EXPECT_FLOAT_EQ(m_bindings.getSpeed(missing.c_str()), 0.0f);

  // Positive control: the same calls on the real emitter answer with its values.
  EXPECT_TRUE(m_bindings.getPlaying(uuid().c_str()));
  EXPECT_FLOAT_EQ(m_bindings.getSpeed(uuid().c_str()), 1.0f);
}

TEST_F(ParticleEmitterBindingsTest, SettersOnAMissingObjectChangeAndRecordNothing)
{
  const auto missing = text(newUuid());

  m_bindings.setPlaying(missing.c_str(), false);
  m_bindings.setSpeed(missing.c_str(), 2.0f);
  m_bindings.restart(missing.c_str());
  EXPECT_FALSE(m_bindings.setEffectUUID(missing.c_str(), text(m_effectUUID).c_str()));

  EXPECT_TRUE(BindingContext::takeComponentEdits().empty());

  m_bindings.setPlaying(uuid().c_str(), false);
  EXPECT_EQ(BindingContext::takeComponentEdits().size(), 1u);
}

TEST_F(ParticleEmitterBindingsTest, GettersReturnTheComponentsValuesAndRecordNoEdit)
{
  m_emitter->setEffect(m_effectUUID);
  m_emitter->setPlaying(false);
  m_emitter->setSpeed(2.5f);
  m_emitter->setDestroyWhenFinished(true);
  m_emitter->setRestartSequence(7);
  m_emitter->setPlayOnStart(false);
  const auto id = uuid();

  EXPECT_EQ(std::string(m_bindings.getEffectUUID(id.c_str())), text(m_effectUUID));
  EXPECT_FALSE(m_bindings.getPlaying(id.c_str()));
  EXPECT_FLOAT_EQ(m_bindings.getSpeed(id.c_str()), 2.5f);
  EXPECT_TRUE(m_bindings.getDestroyWhenFinished(id.c_str()));
  EXPECT_EQ(m_bindings.getRestartSequence(id.c_str()), 7u);
  EXPECT_FALSE(m_bindings.getPlayOnStart(id.c_str()));

  EXPECT_TRUE(BindingContext::takeComponentEdits().empty());
}

TEST_F(ParticleEmitterBindingsTest, SetPlayingRecordsOneEditOnlyWhenTheValueChanges)
{
  const auto id = uuid();
  ASSERT_TRUE(m_emitter->getPlaying());

  m_bindings.setPlaying(id.c_str(), true);
  EXPECT_TRUE(BindingContext::takeComponentEdits().empty());

  m_bindings.setPlaying(id.c_str(), false);
  EXPECT_FALSE(m_emitter->getPlaying());

  const auto edits = BindingContext::takeComponentEdits();
  ASSERT_EQ(edits.size(), 1u);
  EXPECT_EQ(edits[0].first, m_object->getUUID());
  EXPECT_EQ(edits[0].second, m_emitter);
}

TEST_F(ParticleEmitterBindingsTest, SetPlayingOnAStartedEmitterRecordsOneEditAndReadsBack)
{
  const auto id = uuid();
  m_emitter->start();
  ASSERT_TRUE(m_bindings.getPlaying(id.c_str()));

  m_bindings.setPlaying(id.c_str(), false);
  EXPECT_FALSE(m_bindings.getPlaying(id.c_str()));
  EXPECT_FALSE(m_emitter->getPlaying());
  EXPECT_EQ(BindingContext::takeComponentEdits().size(), 1u);

  m_bindings.setPlaying(id.c_str(), false);
  EXPECT_TRUE(BindingContext::takeComponentEdits().empty());

  m_bindings.setPlaying(id.c_str(), true);
  EXPECT_TRUE(m_bindings.getPlaying(id.c_str()));
  EXPECT_EQ(BindingContext::takeComponentEdits().size(), 1u);

  // The live value is discarded with the run: stopping restores the authored playing.
  m_bindings.setPlaying(id.c_str(), false);
  static_cast<void>(BindingContext::takeComponentEdits());
  m_emitter->stop();
  EXPECT_TRUE(m_bindings.getPlaying(id.c_str()));
}

TEST_F(ParticleEmitterBindingsTest, SetPlayOnStartWhileStoppedFollowsIntoPlayingAndRecordsAnEdit)
{
  const auto id = uuid();
  ASSERT_TRUE(m_bindings.getPlaying(id.c_str()));

  m_bindings.setPlayOnStart(id.c_str(), false);
  EXPECT_FALSE(m_bindings.getPlayOnStart(id.c_str()));
  EXPECT_FALSE(m_bindings.getPlaying(id.c_str()));
  EXPECT_EQ(BindingContext::takeComponentEdits().size(), 1u);

  m_bindings.setPlayOnStart(id.c_str(), true);
  EXPECT_TRUE(m_bindings.getPlaying(id.c_str()));
  EXPECT_EQ(BindingContext::takeComponentEdits().size(), 1u);
}

TEST_F(ParticleEmitterBindingsTest, SetPlayOnStartOnAStartedEmitterLeavesPlayingAlone)
{
  const auto id = uuid();
  m_emitter->start();

  m_bindings.setPlayOnStart(id.c_str(), false);

  EXPECT_FALSE(m_bindings.getPlayOnStart(id.c_str()));
  EXPECT_TRUE(m_bindings.getPlaying(id.c_str()));
  EXPECT_EQ(BindingContext::takeComponentEdits().size(), 1u);
}

TEST_F(ParticleEmitterBindingsTest, SetSpeedClampsToTheComponentRange)
{
  const auto id = uuid();

  m_bindings.setSpeed(id.c_str(), 50.0f);
  EXPECT_FLOAT_EQ(m_emitter->getSpeed(), ParticleEmitter::maxSpeed);
  EXPECT_EQ(BindingContext::takeComponentEdits().size(), 1u);

  m_bindings.setSpeed(id.c_str(), -3.0f);
  EXPECT_FLOAT_EQ(m_emitter->getSpeed(), ParticleEmitter::minSpeed);
  EXPECT_EQ(BindingContext::takeComponentEdits().size(), 1u);
}

TEST_F(ParticleEmitterBindingsTest, SetSpeedIgnoresNonFiniteValuesAndRecordsNothing)
{
  const auto id = uuid();

  m_bindings.setSpeed(id.c_str(), std::numeric_limits<float>::quiet_NaN());
  m_bindings.setSpeed(id.c_str(), std::numeric_limits<float>::infinity());

  EXPECT_FLOAT_EQ(m_emitter->getSpeed(), 1.0f);
  EXPECT_TRUE(BindingContext::takeComponentEdits().empty());

  m_bindings.setSpeed(id.c_str(), 3.0f);
  EXPECT_FLOAT_EQ(m_emitter->getSpeed(), 3.0f);
  EXPECT_EQ(BindingContext::takeComponentEdits().size(), 1u);
}

TEST_F(ParticleEmitterBindingsTest, SetSpeedToTheCurrentValueRecordsNothing)
{
  m_bindings.setSpeed(uuid().c_str(), 1.0f);

  EXPECT_TRUE(BindingContext::takeComponentEdits().empty());
}

TEST_F(ParticleEmitterBindingsTest, RestartIncrementsTheSequenceAndRecordsAnEditEachCall)
{
  const auto id = uuid();
  ASSERT_EQ(m_emitter->getRestartSequence(), 0u);

  m_bindings.restart(id.c_str());
  EXPECT_EQ(m_emitter->getRestartSequence(), 1u);
  EXPECT_EQ(m_bindings.getRestartSequence(id.c_str()), 1u);
  EXPECT_EQ(BindingContext::takeComponentEdits().size(), 1u);

  m_bindings.restart(id.c_str());
  EXPECT_EQ(m_emitter->getRestartSequence(), 2u);
  EXPECT_EQ(BindingContext::takeComponentEdits().size(), 1u);
}

TEST_F(ParticleEmitterBindingsTest, PlayOnStartAndDestroyWhenFinishedChangeAndRecordOnce)
{
  const auto id = uuid();

  m_bindings.setDestroyWhenFinished(id.c_str(), true);
  EXPECT_TRUE(m_emitter->getDestroyWhenFinished());
  EXPECT_EQ(BindingContext::takeComponentEdits().size(), 1u);

  m_bindings.setDestroyWhenFinished(id.c_str(), true);
  EXPECT_TRUE(BindingContext::takeComponentEdits().empty());

  m_bindings.setPlayOnStart(id.c_str(), false);
  EXPECT_FALSE(m_emitter->getPlayOnStart());
  EXPECT_EQ(BindingContext::takeComponentEdits().size(), 1u);

  m_bindings.setPlayOnStart(id.c_str(), false);
  EXPECT_TRUE(BindingContext::takeComponentEdits().empty());
}

TEST_F(ParticleEmitterBindingsTest, SetEffectAcceptsARegisteredParticleEffectAndRoundTrips)
{
  const auto id = uuid();

  EXPECT_TRUE(m_bindings.setEffectUUID(id.c_str(), text(m_effectUUID).c_str()));

  EXPECT_EQ(m_emitter->getEffect(), m_effectUUID);
  EXPECT_EQ(std::string(m_bindings.getEffectUUID(id.c_str())), text(m_effectUUID));
  EXPECT_EQ(BindingContext::takeComponentEdits().size(), 1u);

  EXPECT_TRUE(m_bindings.setEffectUUID(id.c_str(), text(m_effectUUID).c_str()));
  EXPECT_TRUE(BindingContext::takeComponentEdits().empty());
}

TEST_F(ParticleEmitterBindingsTest, SetEffectRefusesAWrongTypedOrUnknownAssetWithoutChange)
{
  const auto id = uuid();
  m_emitter->setEffect(m_effectUUID);

  EXPECT_FALSE(m_bindings.setEffectUUID(id.c_str(), text(m_textureUUID).c_str()));
  EXPECT_FALSE(m_bindings.setEffectUUID(id.c_str(), text(newUuid()).c_str()));
  EXPECT_FALSE(m_bindings.setEffectUUID(id.c_str(), "not-a-uuid"));
  EXPECT_FALSE(m_bindings.setEffectUUID(id.c_str(), nullptr));

  EXPECT_EQ(m_emitter->getEffect(), m_effectUUID);
  EXPECT_TRUE(BindingContext::takeComponentEdits().empty());
}

TEST_F(ParticleEmitterBindingsTest, SetEffectWithoutARegistryRefusesAnEffectButStillClears)
{
  const auto id = uuid();
  m_emitter->setEffect(m_effectUUID);
  BindingContext::setAssetRegistry(nullptr);

  EXPECT_FALSE(m_bindings.setEffectUUID(id.c_str(), text(m_effectUUID).c_str()));
  EXPECT_EQ(m_emitter->getEffect(), m_effectUUID);

  EXPECT_TRUE(m_bindings.setEffectUUID(id.c_str(), ""));
  EXPECT_TRUE(m_emitter->getEffect().is_nil());
}

TEST_F(ParticleEmitterBindingsTest, SetEffectClearsOnAnEmptyOrNilUuid)
{
  const auto id = uuid();
  const auto nil = text(uuids::uuid{});

  m_emitter->setEffect(m_effectUUID);
  EXPECT_TRUE(m_bindings.setEffectUUID(id.c_str(), ""));
  EXPECT_TRUE(m_emitter->getEffect().is_nil());
  EXPECT_STREQ(m_bindings.getEffectUUID(id.c_str()), "");
  EXPECT_EQ(BindingContext::takeComponentEdits().size(), 1u);

  m_emitter->setEffect(m_effectUUID);
  EXPECT_TRUE(m_bindings.setEffectUUID(id.c_str(), nil.c_str()));
  EXPECT_TRUE(m_emitter->getEffect().is_nil());
  EXPECT_EQ(BindingContext::takeComponentEdits().size(), 1u);

  EXPECT_TRUE(m_bindings.setEffectUUID(id.c_str(), ""));
  EXPECT_TRUE(BindingContext::takeComponentEdits().empty());
}

TEST_F(ParticleEmitterBindingsTest, VisibilityBindingsRecordOnlyRealChanges)
{
  EXPECT_EQ(m_bindings.getVisibleToPlayers(uuid().c_str()), PlayerVisibility::everyPlayer);

  m_bindings.setHiddenFromOwnCamera(uuid().c_str(), true);
  EXPECT_EQ(BindingContext::takeComponentEdits().size(), 1u);
  m_bindings.setVisibleToPlayers(uuid().c_str(), 4u);
  EXPECT_EQ(BindingContext::takeComponentEdits().size(), 1u);

  m_bindings.setHiddenFromOwnCamera(uuid().c_str(), true);
  m_bindings.setVisibleToPlayers(uuid().c_str(), 4u);
  EXPECT_TRUE(BindingContext::takeComponentEdits().empty());

  EXPECT_TRUE(m_bindings.getHiddenFromOwnCamera(uuid().c_str()));
  EXPECT_EQ(m_emitter->getVisibility(), (PlayerVisibility{ true, 4u }));
}
