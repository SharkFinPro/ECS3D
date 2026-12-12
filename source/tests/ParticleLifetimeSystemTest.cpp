#include <gtest/gtest.h>

#include "TestScene.h"
#include "ParticleLifetimeSystem.h"
#include "assets/AssetRegistry.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/ParticleEmitter.h"

#include <memory>
#include <string>
#include <uuid.h>
#include <vector>

namespace {
  constexpr float dt = 1.0f / 60.0f;

  // A layer that emits for 1.0 s with 0.5 s particles: it finishes at 1.5 s, destroyed at 1.75 s with the grace
  // (105 ticks). The margins below stay several ticks clear of that boundary.
  constexpr int ticksBeforeFinish = 95;
  constexpr int ticksPastFinish = 115;

  constexpr const char* oneShotBody =
    R"({"version":1,"layers":[{"name":"Burst","duration":1.0,"looping":false,"lifetime":{"min":0.5,"max":0.5}}]})";
  constexpr const char* loopingBody =
    R"({"version":1,"layers":[{"name":"Loop","duration":1.0,"looping":true,"lifetime":{"min":0.5,"max":0.5}}]})";

  class ParticleLifetimeSystemTest : public testing::Test {
  protected:
    void SetUp() override
    {
      m_scene = fixtures::makeScene();
      m_oneShot = m_scene.objectManager->createUUID();
      m_looping = m_scene.objectManager->createUUID();
      m_registry.registerAsset({ .uuid = m_oneShot, .type = AssetType::ParticleEffect, .path = "OneShot",
                                 .body = oneShotBody });
      m_registry.registerAsset({ .uuid = m_looping, .type = AssetType::ParticleEffect, .path = "Looping",
                                 .body = loopingBody });
      ASSERT_NE(m_registry.particleEffect(m_oneShot), nullptr);
      ASSERT_NE(m_registry.particleEffect(m_looping), nullptr);
    }

    std::shared_ptr<ParticleEmitter> addEmitter(const uuids::uuid& effect, const bool destroyWhenFinished = true)
    {
      m_object = fixtures::addObject(m_scene, "Emitter");
      auto emitter = std::make_shared<ParticleEmitter>();
      emitter->setEffect(effect);
      emitter->setDestroyWhenFinished(destroyWhenFinished);
      m_object->addComponent(emitter);
      m_scene.objectManager->start();
      return emitter;
    }

    // Every uuid marked across the ticks, in order.
    std::vector<uuids::uuid> run(const int ticks)
    {
      std::vector<uuids::uuid> marked;
      for (int tick = 0; tick < ticks; ++tick)
      {
        for (const auto& uuid : m_system.fixedUpdate(*m_scene.objectManager, m_registry, dt))
        {
          marked.push_back(uuid);
        }
      }
      return marked;
    }

    fixtures::Scene m_scene;
    AssetRegistry m_registry;
    ParticleLifetimeSystem m_system;
    std::shared_ptr<Object> m_object;
    uuids::uuid m_oneShot;
    uuids::uuid m_looping;
  };
}

TEST_F(ParticleLifetimeSystemTest, AOneShotIsDestroyedAfterItsDurationAndTheGraceAndNotBefore)
{
  addEmitter(m_oneShot);

  EXPECT_TRUE(run(ticksBeforeFinish).empty());
  EXPECT_FALSE(m_scene.objectManager->isMarkedForDeletion(m_object));

  const auto marked = run(ticksPastFinish - ticksBeforeFinish);
  ASSERT_EQ(marked.size(), 1u);
  EXPECT_EQ(marked.front(), m_object->getUUID());
  EXPECT_TRUE(m_scene.objectManager->isMarkedForDeletion(m_object));
}

TEST_F(ParticleLifetimeSystemTest, AnObjectIsReportedOnceEvenWhileItStaysInTheList)
{
  addEmitter(m_oneShot);

  EXPECT_EQ(run(ticksPastFinish).size(), 1u);
  EXPECT_TRUE(run(30).empty());
}

TEST_F(ParticleLifetimeSystemTest, DoubleSpeedFinishesInHalfTheTicks)
{
  const auto emitter = addEmitter(m_oneShot);
  emitter->setSpeed(2.0f);

  EXPECT_TRUE(run(ticksBeforeFinish / 2).empty());
  EXPECT_EQ(run((ticksPastFinish - ticksBeforeFinish / 2) / 2).size(), 1u);
}

TEST_F(ParticleLifetimeSystemTest, ZeroSpeedFreezesTheClockUntilSpeedReturns)
{
  const auto emitter = addEmitter(m_oneShot);
  emitter->setSpeed(0.0f);

  EXPECT_TRUE(run(ticksPastFinish * 2).empty());

  emitter->setSpeed(1.0f);
  EXPECT_TRUE(run(ticksBeforeFinish).empty());
  EXPECT_EQ(run(ticksPastFinish - ticksBeforeFinish).size(), 1u);
}

TEST_F(ParticleLifetimeSystemTest, ANotPlayingEmitterNeverFinishesUntilItStartsPlaying)
{
  const auto emitter = addEmitter(m_oneShot);
  emitter->setPlaying(false);

  EXPECT_TRUE(run(ticksPastFinish * 2).empty());

  emitter->setPlaying(true);
  EXPECT_TRUE(run(ticksBeforeFinish).empty());
  EXPECT_EQ(run(ticksPastFinish - ticksBeforeFinish).size(), 1u);
}

TEST_F(ParticleLifetimeSystemTest, StoppingMidPlayDoesNotStopTheClock)
{
  const auto emitter = addEmitter(m_oneShot);

  EXPECT_TRUE(run(ticksBeforeFinish / 2).empty());
  emitter->setPlaying(false);
  EXPECT_EQ(run(ticksPastFinish).size(), 1u);
}

TEST_F(ParticleLifetimeSystemTest, ARestartResetsTheClock)
{
  const auto emitter = addEmitter(m_oneShot);

  EXPECT_TRUE(run(ticksBeforeFinish).empty());
  emitter->restart();

  // Without the restart this stretch would run past the finish.
  EXPECT_TRUE(run(ticksBeforeFinish).empty());
  EXPECT_EQ(run(ticksPastFinish - ticksBeforeFinish).size(), 1u);
}

TEST_F(ParticleLifetimeSystemTest, ChangingTheEffectResetsTheClock)
{
  const auto emitter = addEmitter(m_oneShot);

  EXPECT_TRUE(run(ticksBeforeFinish).empty());
  emitter->setEffect(m_looping);
  EXPECT_TRUE(run(1).empty());
  emitter->setEffect(m_oneShot);

  EXPECT_TRUE(run(ticksBeforeFinish).empty());
  EXPECT_EQ(run(ticksPastFinish - ticksBeforeFinish).size(), 1u);
}

TEST_F(ParticleLifetimeSystemTest, ALoopingEffectIsNeverDestroyedButTheSameObjectOnAOneShotIs)
{
  const auto emitter = addEmitter(m_looping);

  EXPECT_TRUE(run(ticksPastFinish * 3).empty());

  emitter->setEffect(m_oneShot);
  EXPECT_EQ(run(ticksPastFinish).size(), 1u);
}

TEST_F(ParticleLifetimeSystemTest, WithoutDestroyWhenFinishedNothingIsDestroyedUntilItIsTurnedOn)
{
  const auto emitter = addEmitter(m_oneShot, false);

  EXPECT_TRUE(run(ticksPastFinish).empty());

  emitter->setDestroyWhenFinished(true);
  EXPECT_EQ(run(1).size(), 1u);
}

TEST_F(ParticleLifetimeSystemTest, AnUnknownEffectIsNeverDestroyedAndAKnownOneIs)
{
  const auto emitter = addEmitter(m_scene.objectManager->createUUID());

  EXPECT_TRUE(run(ticksPastFinish).empty());

  emitter->setEffect(m_oneShot);
  EXPECT_EQ(run(ticksPastFinish).size(), 1u);
}

TEST_F(ParticleLifetimeSystemTest, ResetRestartsTheClock)
{
  addEmitter(m_oneShot);

  EXPECT_TRUE(run(ticksBeforeFinish).empty());
  m_system.reset();

  EXPECT_TRUE(run(ticksBeforeFinish).empty());
  EXPECT_EQ(run(ticksPastFinish - ticksBeforeFinish).size(), 1u);
}
