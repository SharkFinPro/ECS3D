#include <gtest/gtest.h>

#include "AnimationSystem.h"
#include "TestScene.h"
#include "animation/AnimationPlayback.h"
#include "assets/AnimationAssets.h"
#include "assets/AssetRegistry.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/Animator.h"

#include <NewUuid.h>
#include <glm/vec3.hpp>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>
#include <uuid.h>

namespace {
  constexpr float tickSeconds = 1.0f / 50.0f;
  // A 1 s clip takes 50 ticks, and the clock tail is 25.
  constexpr uint64_t clipTicks = 50;
  constexpr uint64_t tailTicks = 25;

  class AnimationSystemTest : public testing::Test {
  protected:
    void SetUp() override
    {
      const auto model = newUuid();
      m_registry.registerAsset(makeSkeletonRecord(model, Skeleton::create({ Bone{ .name = "hip" } }).value()));
      const BoneTrack track{ "hip", {}, { glm::vec3(1.0f) }, {} };
      const auto record = makeClipRecord(model, { .name = "walk", .duration = 1.0f, .tracks = { track } });
      m_registry.registerAsset(record);
      m_clip = record.uuid;
      ASSERT_NE(m_registry.animationClip(m_clip), nullptr);
    }

    std::shared_ptr<Animator> addAnimator(const bool loop = false, const float speed = 1.0f)
    {
      m_object = fixtures::addObject(m_scene, "Animated");
      auto animator = std::make_shared<Animator>();
      animator->setClip(m_clip);
      animator->setLoop(loop);
      animator->setSpeed(speed);
      m_object->addComponent(animator);

      return animator;
    }

    AnimationSystem::Changed step(const uint64_t tick)
    {
      return m_system.fixedUpdate(*m_scene.objectManager, m_registry, tick, tickSeconds);
    }

    // The ticks in (from, to] that reported a finished clip.
    std::vector<uint64_t> finishTicks(const uint64_t from, const uint64_t to)
    {
      std::vector<uint64_t> ticks;
      for (uint64_t tick = from + 1; tick <= to; ++tick)
      {
        step(tick);
        ticks.insert(ticks.end(), m_system.finished().size(), tick);
      }

      return ticks;
    }

    fixtures::Scene m_scene = fixtures::makeScene();
    AssetRegistry m_registry;
    AnimationSystem m_system;
    std::shared_ptr<Object> m_object;
    uuids::uuid m_clip;
  };
}

TEST_F(AnimationSystemTest, StartInitializesEveryAnimatorOnce)
{
  const auto animator = addAnimator();

  const auto started = AnimationSystem::start(*m_scene.objectManager, 5);

  ASSERT_EQ(started.size(), 1u);
  EXPECT_EQ(started[0].first, m_object->getUUID());
  EXPECT_EQ(started[0].second, animator);
  EXPECT_EQ(animator->getState().clip, m_clip);
  EXPECT_EQ(animator->getState().startTick, 5u);
  EXPECT_TRUE(AnimationSystem::start(*m_scene.objectManager, 9).empty());
  EXPECT_TRUE(step(10).empty());
  EXPECT_EQ(animator->getState().startTick, 5u);
}

TEST_F(AnimationSystemTest, AnObjectAddedLaterStartsOnItsFirstTick)
{
  EXPECT_TRUE(step(1).empty());
  const auto animator = addAnimator();

  EXPECT_EQ(step(7).size(), 1u);
  EXPECT_EQ(animator->getState().startTick, 7u);
}

TEST_F(AnimationSystemTest, APlayBeforeTheFirstTickSurvivesOnceStarted)
{
  const auto animator = addAnimator();
  EXPECT_TRUE(animator->startIfNeeded(3));
  animator->play(m_clip, 0.5f, 0.25f, 3);
  const auto played = animator->getState();

  EXPECT_TRUE(step(4).empty());

  EXPECT_EQ(animator->getState(), played);
}

TEST_F(AnimationSystemTest, AOneShotFinishesOnceOnItsLastTickAndAgainAfterAnotherPlay)
{
  const auto animator = addAnimator();
  step(10);

  EXPECT_EQ(finishTicks(10, 200), std::vector<uint64_t>{ 10 + clipTicks });

  animator->play(m_clip, 0.0f, 0.0f, 200);
  EXPECT_EQ(finishTicks(200, 400), std::vector<uint64_t>{ 200 + clipTicks });
}

TEST_F(AnimationSystemTest, TheFinishedEventNamesTheObjectAndTheClip)
{
  addAnimator();
  step(10);

  step(10 + clipTicks);

  ASSERT_EQ(m_system.finished().size(), 1u);
  EXPECT_EQ(m_system.finished()[0].object, m_object->getUUID());
  EXPECT_EQ(m_system.finished()[0].clipName, "walk");
}

TEST_F(AnimationSystemTest, ABackwardOneShotFinishes)
{
  addAnimator(false, -1.0f);
  step(10);

  EXPECT_EQ(finishTicks(10, 200), std::vector<uint64_t>{ 10 + clipTicks });
}

TEST_F(AnimationSystemTest, OnlyTheOneShotFinishesBesideALoop)
{
  addAnimator(true);
  addAnimator(false);
  const auto oneShot = m_object;
  step(10);

  std::vector<uuids::uuid> finished;
  for (uint64_t tick = 11; tick <= 200; ++tick)
  {
    step(tick);
    for (const auto& event : m_system.finished())
    {
      finished.push_back(event.object);
    }
  }

  EXPECT_EQ(finished, std::vector<uuids::uuid>{ oneShot->getUUID() });
}

TEST_F(AnimationSystemTest, APauseKeepsThePhaseAndDelaysTheFinish)
{
  const auto animator = addAnimator();
  step(10);
  const float phase = phaseAt(animator->getState(), 30.0, tickSeconds, 1.0f);

  m_system.pause(30);
  // A second pause does not move the first one.
  m_system.pause(60);
  const auto resumed = m_system.resume(*m_scene.objectManager, 130);

  ASSERT_EQ(resumed.size(), 1u);
  EXPECT_EQ(resumed[0].second, animator);
  EXPECT_NEAR(phaseAt(animator->getState(), 130.0, tickSeconds, 1.0f), phase, 1e-5f);
  EXPECT_TRUE(m_system.resume(*m_scene.objectManager, 130).empty());
  EXPECT_EQ(finishTicks(130, 300), std::vector<uint64_t>{ 10 + clipTicks + 100 });
}

TEST_F(AnimationSystemTest, WhatIsSetAtThePausesTickKeepsItsPhaseAcrossTheResume)
{
  const auto animator = addAnimator(true);
  const auto spawned = addAnimator(true);
  step(10);
  EXPECT_FALSE(m_system.pausedAt());
  m_system.pause(30);
  ASSERT_EQ(m_system.pausedAt(), std::optional<uint64_t>(30));
  const float phase = phaseAt(animator->getState(), 30.0, tickSeconds, 1.0f);

  // As a handler and a spawn made during the pause do.
  animator->setSpeed(2.0f, *m_system.pausedAt(), tickSeconds, 1.0f);
  spawned->play(m_clip, 0.0f, 0.25f, *m_system.pausedAt());
  static_cast<void>(m_system.resume(*m_scene.objectManager, 130));

  EXPECT_FALSE(m_system.pausedAt());
  EXPECT_NEAR(phaseAt(animator->getState(), 130.0, tickSeconds, 1.0f), phase, 1e-5f);
  EXPECT_EQ(spawned->getState().startTick, 130u);
  EXPECT_EQ(spawned->getState().startPhase, 0.25f);
}

TEST_F(AnimationSystemTest, AnObjectSpawnedAtThePausesTickStartsWhereTheResumeIs)
{
  step(10);
  m_system.pause(30);

  // As BindingContext::takeSpawned does with the tick scripts have while paused.
  const auto spawned = addAnimator(true);
  startAnimators({ m_object }, *m_system.pausedAt());
  static_cast<void>(m_system.resume(*m_scene.objectManager, 130));

  EXPECT_EQ(spawned->getState().startTick, 130u);
  EXPECT_EQ(spawned->getState().startPhase, 0.0f);
}

TEST_F(AnimationSystemTest, AFinishedEventGoesStaleOnceItsAnimatorPlaysStopsOrGoes)
{
  const auto played = addAnimator();
  const auto stopped = addAnimator();
  const auto adjusted = addAnimator();
  const auto removed = addAnimator();
  const auto removedObject = m_object;
  addAnimator();
  const auto destroyed = m_object;
  step(10);
  step(10 + clipTicks);

  const auto finished = m_system.finished();
  ASSERT_EQ(finished.size(), 5u);
  const auto holds = [this](const FinishedAnimation& event) {
    return AnimationSystem::stillFinished(*m_scene.objectManager, event);
  };
  for (const auto& event : finished)
  {
    EXPECT_TRUE(holds(event));
  }

  played->play(m_clip, 0.0f, 0.0f, 10 + clipTicks);
  stopped->stop(0.0f, 10 + clipTicks);
  adjusted->setSpeed(2.0f, 10 + clipTicks, tickSeconds, 1.0f);
  removedObject->removeComponent(removed);
  m_scene.objectManager->removeObject(destroyed);

  EXPECT_FALSE(holds(finished[0]));
  EXPECT_FALSE(holds(finished[1]));
  EXPECT_TRUE(holds(finished[2]));
  EXPECT_FALSE(holds(finished[3]));
  EXPECT_FALSE(holds(finished[4]));

  // A new one in the removed one's place has its sequence, 0.
  removedObject->addComponent(std::make_shared<Animator>());
  EXPECT_FALSE(holds(finished[3]));

  m_scene.objectManager->deleteObjectsMarkedForDeletion();
  EXPECT_FALSE(holds(finished[4]));
}

TEST_F(AnimationSystemTest, TheClockIsNeededWhilePlayingAndForATailAfter)
{
  addAnimator();
  EXPECT_FALSE(m_system.needsClock(1));
  step(10);
  EXPECT_TRUE(m_system.needsClock(10));

  static_cast<void>(finishTicks(10, 100));
  const uint64_t lastPlaying = 10 + clipTicks - 1;

  EXPECT_TRUE(m_system.needsClock(lastPlaying + tailTicks));
  EXPECT_FALSE(m_system.needsClock(lastPlaying + tailTicks + 1));

  m_system.reset();
  EXPECT_FALSE(m_system.needsClock(lastPlaying));
}

TEST_F(AnimationSystemTest, AFadeToRestAndAGlideAtSpeedZeroNeedTheClock)
{
  const auto animator = addAnimator(true, 0.0f);
  step(10);
  step(11);
  step(12);
  EXPECT_FALSE(m_system.needsClock(12 + tailTicks));

  animator->stop(1.0f, 100);
  step(100 + clipTicks - 1);
  EXPECT_TRUE(m_system.needsClock(100 + clipTicks - 1));

  m_system.reset();
  step(101 + clipTicks);
  step(102 + clipTicks);
  EXPECT_FALSE(m_system.needsClock(102 + clipTicks + tailTicks));

  animator->play(m_clip, 0.0f, 0.0f, 300);
  animator->setPhase(0.5f, 1.0f, 301);
  step(302);
  EXPECT_TRUE(m_system.needsClock(302));
}

TEST_F(AnimationSystemTest, AStateThatDoesNotAnimateNeedsTheClockUntilViewsReachIt)
{
  const auto animator = addAnimator();
  static_cast<void>(finishTicks(10, 200));
  ASSERT_FALSE(m_system.needsClock(200));

  // Set after the step of 200, and the next one is late.
  animator->stop(0.0f, 200);
  step(205);
  EXPECT_TRUE(m_system.needsClock(205 + tailTicks));

  step(206);
  EXPECT_FALSE(m_system.needsClock(206 + tailTicks));
}

TEST_F(AnimationSystemTest, AReplacedFadeOrGlideKeepsTheClockUntilItEnds)
{
  for (const bool glides : { false, true })
  {
    m_scene = fixtures::makeScene();
    m_system.reset();
    const auto animator = addAnimator(true, 0.0f);
    step(10);
    glides ? animator->setPhase(0.5f, 1.0f, 100) : animator->play(m_clip, 1.0f, 0.0f, 100);
    step(101);

    animator->markStateSent();
    animator->setSpeed(0.0f, 101, tickSeconds, 1.0f);
    ASSERT_EQ(animator->getState().blendSeconds, 0.0f) << glides;
    step(102);

    EXPECT_TRUE(m_system.needsClock(100 + clipTicks + tailTicks - 1)) << glides;
    EXPECT_FALSE(m_system.needsClock(100 + clipTicks + tailTicks + 1)) << glides;

    m_system.reset();
    EXPECT_FALSE(m_system.needsClock(103)) << glides;
  }
}

TEST_F(AnimationSystemTest, APauseMovesTheEndOfAReplacedFade)
{
  const auto animator = addAnimator(true, 0.0f);
  step(10);
  animator->play(m_clip, 1.0f, 0.0f, 100);
  step(101);
  animator->markStateSent();
  animator->setSpeed(0.0f, 101, tickSeconds, 1.0f);
  step(102);

  m_system.pause(110);
  static_cast<void>(m_system.resume(*m_scene.objectManager, 1110));
  step(1111);

  EXPECT_TRUE(m_system.needsClock(1100 + clipTicks + tailTicks - 1));
  EXPECT_FALSE(m_system.needsClock(1100 + clipTicks + tailTicks + 1));
}

TEST_F(AnimationSystemTest, TheLongestFadeATimeCanHoldKeepsTheClock)
{
  const auto animator = addAnimator(true, 0.0f);
  step(10);
  animator->stop(std::numeric_limits<float>::max(), 100);
  step(101);
  animator->markStateSent();
  animator->stop(0.0f, 101);
  step(102);

  EXPECT_TRUE(m_system.needsClock(uint64_t{ 1 } << 60));
}

TEST_F(AnimationSystemTest, TheFirstStepTakesEveryStateAsNew)
{
  // As a script's start leaves them: stamped before the first step, by more than a tick after a slow start.
  for (const uint64_t firstStep : { 6, 40 })
  {
    m_scene = fixtures::makeScene();
    m_system.reset();
    const auto animator = addAnimator(true, 0.0f);
    static_cast<void>(AnimationSystem::start(*m_scene.objectManager, 5));
    animator->setSpeed(0.0f, 5, tickSeconds, 1.0f);
    animator->setPhase(0.5f, 0.0f, 5);

    step(firstStep);
    EXPECT_TRUE(m_system.needsClock(firstStep + tailTicks)) << firstStep;

    step(firstStep + 1);
    EXPECT_FALSE(m_system.needsClock(firstStep + 1 + tailTicks)) << firstStep;
  }
}

TEST_F(AnimationSystemTest, AClipThatIsNotRegisteredNeitherPlaysNorFinishes)
{
  const auto animator = addAnimator();
  animator->setClip(newUuid());

  EXPECT_EQ(finishTicks(10, 100), std::vector<uint64_t>{});
  EXPECT_FALSE(m_system.needsClock(100));
}

TEST_F(AnimationSystemTest, ADuplicateMadeMidClipKeepsItsStateAndFinishesWithItsSource)
{
  const auto animator = addAnimator();
  const auto source = m_object;
  const auto child = fixtures::addChildObject(m_scene, "Child", source);
  const auto childAnimator = std::make_shared<Animator>();
  childAnimator->setClip(m_clip);
  childAnimator->setLoop(false);
  child->addComponent(childAnimator);
  m_scene.objectManager->start();
  step(10);

  m_scene.objectManager->duplicateObject(source);
  const auto copy = m_scene.objectManager->getObjects().back();

  const auto copied = copy->getComponent<Animator>(ComponentType::animator);
  const auto copiedChild = copy->getChildren().at(0)->getComponent<Animator>(ComponentType::animator);
  EXPECT_EQ(copied->getState(), animator->getState());
  EXPECT_EQ(copiedChild->getState(), childAnimator->getState());
  EXPECT_TRUE(step(11).empty());
  EXPECT_EQ(finishTicks(11, 200), std::vector<uint64_t>(4, 10 + clipTicks));
}

TEST_F(AnimationSystemTest, ADuplicateOfAFinishedOneShotDoesNotFinishAgain)
{
  addAnimator();
  const auto source = m_object;
  m_scene.objectManager->start();
  step(10);
  ASSERT_EQ(finishTicks(10, 100), std::vector<uint64_t>{ 10 + clipTicks });

  m_scene.objectManager->duplicateObject(source);

  EXPECT_EQ(finishTicks(100, 300), std::vector<uint64_t>{});
}

TEST_F(AnimationSystemTest, SpawnedSubtreesStartAndStartedOnesAreLeftAlone)
{
  const auto root = addAnimator();
  const auto rootObject = m_object;
  const auto child = fixtures::addChildObject(m_scene, "Child", rootObject);
  const auto childAnimator = std::make_shared<Animator>();
  childAnimator->setClip(m_clip);
  child->addComponent(childAnimator);
  EXPECT_TRUE(root->startIfNeeded(3));

  startAnimators({ rootObject }, 8);

  EXPECT_EQ(root->getState().startTick, 3u);
  EXPECT_EQ(childAnimator->getState().clip, m_clip);
  EXPECT_EQ(childAnimator->getState().startTick, 8u);
  EXPECT_TRUE(step(9).empty());
}
