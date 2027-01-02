#include <gtest/gtest.h>

#include "AnimationSystem.h"
#include "TestScene.h"
#include "animation/AnimationPlayback.h"
#include "assets/AnimationAssets.h"
#include "assets/AssetRegistry.h"
#include "bindings/AnimatorBindings.h"
#include "bindings/BindingContext.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/Animator.h"
#include "objects/components/ModelRenderer.h"

#include <NewUuid.h>
#include <Protocol.h>
#include <glm/vec3.hpp>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <uuid.h>

namespace {
  constexpr float stepSeconds = 1.0f / 50.0f;
  constexpr float notANumber = std::numeric_limits<float>::quiet_NaN();
  constexpr float infinity = std::numeric_limits<float>::infinity();
  // A 1 s clip takes 50 ticks.
  constexpr std::uint64_t clipTicks = 50;

  class AnimatorBindingsTest : public testing::Test {
  protected:
    void SetUp() override
    {
      m_model = addModel("models/knight.glb");
      m_registry.registerAsset(makeSkeletonRecord(m_model, hip()));
      m_walk = addClip(m_model, "walk");
      m_run = addClip(m_model, "run");

      m_animator = std::make_shared<Animator>();
      m_object = addAnimated("Knight", m_model, m_animator);
      m_id = uuids::to_string(m_object->getUUID());

      BindingContext::setObjectManager(m_scene.objectManager.get());
      BindingContext::setAssetRegistry(&m_registry);
      BindingContext::setStepSeconds(stepSeconds);
      BindingContext::setTick(0);
      m_bindings = AnimatorBindingsProvider::getBindings();
      m_scene.objectManager->start();
    }

    void TearDown() override
    {
      BindingContext::setObjectManager(nullptr);
      BindingContext::setAssetRegistry(nullptr);
      BindingContext::setTick(0);
      static_cast<void>(BindingContext::takeSpawned());
      static_cast<void>(BindingContext::takeComponentEdits());
    }

    [[nodiscard]] static Skeleton hip()
    {
      return Skeleton::create({ Bone{ .name = "hip" } }).value();
    }

    uuids::uuid addModel(const std::string& path, const uuids::uuid& skeleton = {})
    {
      const auto model = newUuid();
      m_registry.registerAsset({ .uuid = model, .type = AssetType::Model, .path = path, .skeleton = skeleton });
      return model;
    }

    uuids::uuid addClip(const uuids::uuid& model, const std::string& name)
    {
      const BoneTrack track{ "hip", {}, { glm::vec3(1.0f) }, {} };
      const auto record = makeClipRecord(model, { .name = name, .duration = 1.0f, .tracks = { track } });
      m_registry.registerAsset(record);
      EXPECT_NE(m_registry.animationClip(record.uuid), nullptr) << name;
      return record.uuid;
    }

    std::shared_ptr<Object> addAnimated(const std::string& name, const uuids::uuid& model,
                                        const std::shared_ptr<Animator>& animator)
    {
      auto object = fixtures::addObject(m_scene, name);
      auto renderer = std::make_shared<ModelRenderer>();
      renderer->setModelUUID(model);
      object->addComponent(renderer);
      object->addComponent(animator);
      return object;
    }

    [[nodiscard]] bool play(const char* clip, const float blend = 0.0f, const float phase = notANumber) const
    {
      return m_bindings.play(m_id.c_str(), clip, blend, phase);
    }

    [[nodiscard]] AnimationState state() const
    {
      return m_animator->getState();
    }

    // Starts the component and empties the buffer, so a later count is of the change alone.
    void startQuietly() const
    {
      static_cast<void>(m_bindings.getSpeed(m_id.c_str()));
      static_cast<void>(BindingContext::takeComponentEdits());
    }

    [[nodiscard]] static std::size_t edits()
    {
      return BindingContext::takeComponentEdits().size();
    }

    fixtures::Scene m_scene = fixtures::makeScene();
    AssetRegistry m_registry;
    std::shared_ptr<Object> m_object;
    std::shared_ptr<Animator> m_animator;
    AnimatorBindings m_bindings{};
    uuids::uuid m_model;
    uuids::uuid m_walk;
    uuids::uuid m_run;
    std::string m_id;
  };
}

TEST_F(AnimatorBindingsTest, PlayByNameAndByUuidStartsTheClip)
{
  EXPECT_TRUE(play("run", 0.25f));
  EXPECT_EQ(state().clip, m_run);
  EXPECT_EQ(state().blendSeconds, 0.25f);
  EXPECT_EQ(state().sequence, 1);
  EXPECT_EQ(edits(), 1u);

  EXPECT_TRUE(m_bindings.playClip(m_id.c_str(), uuids::to_string(m_walk).c_str(), 0.0f, notANumber));
  EXPECT_EQ(state().clip, m_walk);
  EXPECT_EQ(state().sequence, 2);
  EXPECT_EQ(edits(), 1u);

  // The same clip again starts it again.
  EXPECT_TRUE(play("walk"));
  EXPECT_EQ(state().sequence, 3);
  EXPECT_EQ(edits(), 1u);
}

TEST_F(AnimatorBindingsTest, ANameIsLookedUpAmongTheClipsOfTheModelsSkeleton)
{
  const auto other = addModel("models/troll.glb");
  m_registry.registerAsset(makeSkeletonRecord(other, hip()));
  const auto otherRun = addClip(other, "run");
  const auto roar = addClip(other, "roar");
  const auto squire = addModel("models/squire.glb", animationAssetId(m_model, "skeleton"));

  EXPECT_TRUE(play("run"));
  EXPECT_EQ(state().clip, m_run);
  EXPECT_FALSE(play("roar"));

  const auto renderer = m_object->getComponent<ModelRenderer>(ComponentType::modelRenderer);
  renderer->setModelUUID(other);
  EXPECT_TRUE(play("run"));
  EXPECT_EQ(state().clip, otherRun);
  EXPECT_TRUE(play("roar"));
  EXPECT_EQ(state().clip, roar);

  // A model that names another's skeleton plays its clips.
  renderer->setModelUUID(squire);
  EXPECT_TRUE(play("run"));
  EXPECT_EQ(state().clip, m_run);
}

TEST_F(AnimatorBindingsTest, ARefusedPlayChangesAndRecordsNothing)
{
  const char* id = m_id.c_str();
  const auto nil = uuids::to_string(uuids::uuid{});
  const auto model = uuids::to_string(m_model);
  const auto missing = uuids::to_string(newUuid());

  EXPECT_FALSE(play("jump"));
  EXPECT_FALSE(play(""));
  EXPECT_FALSE(play(nullptr));
  EXPECT_FALSE(m_bindings.playClip(id, "not a uuid", 0.0f, notANumber));
  EXPECT_FALSE(m_bindings.playClip(id, nil.c_str(), 0.0f, notANumber));
  EXPECT_FALSE(m_bindings.playClip(id, model.c_str(), 0.0f, notANumber));
  EXPECT_FALSE(m_bindings.playClip(id, missing.c_str(), 0.0f, notANumber));
  EXPECT_FALSE(m_bindings.playClip(id, nullptr, 0.0f, notANumber));

  const auto renderer = m_object->getComponent<ModelRenderer>(ComponentType::modelRenderer);
  renderer->setModelUUID(addModel("models/crate.glb"));
  EXPECT_FALSE(play("run"));
  m_object->removeComponent(renderer);
  EXPECT_FALSE(play("run"));

  EXPECT_EQ(state(), AnimationState{});
  EXPECT_EQ(edits(), 0u);

  // The same component takes a clip by uuid, which needs no model.
  EXPECT_TRUE(m_bindings.playClip(id, uuids::to_string(m_run).c_str(), 0.0f, notANumber));
  EXPECT_EQ(edits(), 1u);
}

TEST_F(AnimatorBindingsTest, AWrongUuidOrAMissingComponentDoesNothing)
{
  const auto bare = fixtures::addObject(m_scene, "Bare");
  const auto bareId = uuids::to_string(bare->getUUID());
  const auto unknown = uuids::to_string(newUuid());
  const auto walk = uuids::to_string(m_walk);

  for (const char* id : { bareId.c_str(), unknown.c_str(), "not a uuid", static_cast<const char*>(nullptr) })
  {
    EXPECT_FALSE(m_bindings.has(id));
    EXPECT_FALSE(m_bindings.play(id, "walk", 0.0f, notANumber));
    EXPECT_FALSE(m_bindings.playClip(id, walk.c_str(), 0.0f, notANumber));
    m_bindings.stop(id, 0.0f);
    m_bindings.setSpeed(id, 2.0f);
    m_bindings.setPhase(id, 0.5f, 0.0f);
    m_bindings.setLoop(id, false);
    EXPECT_EQ(m_bindings.getSpeed(id), 0.0f);
    EXPECT_EQ(m_bindings.getPhase(id), 0.0f);
    EXPECT_FALSE(m_bindings.getLoop(id));
    EXPECT_STREQ(m_bindings.getClipName(id), "");
    EXPECT_FALSE(m_bindings.isFinished(id));
  }

  EXPECT_EQ(edits(), 0u);
  EXPECT_TRUE(m_bindings.has(m_id.c_str()));
  // Asking whether it is there starts nothing.
  EXPECT_EQ(edits(), 0u);
}

TEST_F(AnimatorBindingsTest, AReadBeforeTheFirstTickStartsTheComponentAndRecordsIt)
{
  m_animator->setClip(m_walk);
  m_animator->setSpeed(2.0f);
  m_animator->setLoop(false);

  EXPECT_STREQ(m_bindings.getClipName(m_id.c_str()), "walk");
  EXPECT_EQ(state().speed, 2.0f);
  EXPECT_FALSE(m_bindings.getLoop(m_id.c_str()));
  EXPECT_EQ(edits(), 1u);

  EXPECT_EQ(m_bindings.getSpeed(m_id.c_str()), 2.0f);
  EXPECT_EQ(edits(), 0u);
}

TEST_F(AnimatorBindingsTest, AStartPhaseReachesTheStateAndNoneBeginsAtTheEndTheSpeedRunsFrom)
{
  EXPECT_TRUE(play("walk", 0.0f, 0.5f));
  EXPECT_EQ(state().startPhase, 0.5f);

  EXPECT_TRUE(play("walk"));
  EXPECT_EQ(state().startPhase, 0.0f);

  m_bindings.setSpeed(m_id.c_str(), -1.0f);
  EXPECT_TRUE(play("run"));
  EXPECT_EQ(state().startPhase, 1.0f);

  EXPECT_TRUE(play("run", 0.0f, 0.0f));
  EXPECT_EQ(state().startPhase, 0.0f);
}

TEST_F(AnimatorBindingsTest, PlayThenSetSpeedInOneTickRecordsOneEditThatKeepsTheFade)
{
  EXPECT_TRUE(play("run", 0.25f));
  m_bindings.setSpeed(m_id.c_str(), 2.0f);

  const auto recorded = BindingContext::takeComponentEdits();
  ASSERT_EQ(recorded.size(), 1u);
  EXPECT_EQ(recorded.front().first, m_object->getUUID());

  net::Message message(net::MessageType::undefined);
  recorded.front().second->pack(message);
  net::MessageReader reader(message);
  static_cast<void>(reader.read<ComponentType>());
  Animator view;
  view.unpack(reader);

  EXPECT_EQ(view.getState().clip, m_run);
  EXPECT_EQ(view.getState().blendSeconds, 0.25f);
  EXPECT_EQ(view.getState().sequence, 1);
  EXPECT_EQ(view.getState().speed, 2.0f);
}

TEST_F(AnimatorBindingsTest, StopClearsAPlayingClipAndLeavesNoClipAlone)
{
  startQuietly();

  m_bindings.stop(m_id.c_str(), 0.5f);
  EXPECT_EQ(state().sequence, 0);
  EXPECT_EQ(edits(), 0u);

  EXPECT_TRUE(play("walk"));
  static_cast<void>(BindingContext::takeComponentEdits());
  BindingContext::setTick(3);
  m_bindings.stop(m_id.c_str(), 0.5f);

  EXPECT_TRUE(state().clip.is_nil());
  EXPECT_EQ(state().sequence, 2);
  EXPECT_EQ(state().blendSeconds, 0.5f);
  EXPECT_EQ(edits(), 1u);
  EXPECT_STREQ(m_bindings.getClipName(m_id.c_str()), "");
}

TEST_F(AnimatorBindingsTest, ASpeedChangeUnderTwoPercentIsIgnored)
{
  struct Case {
    float from;
    float to;
    bool applies;
  };

  const Case cases[] = {
    { 1.0f, 1.015f, false }, { 1.0f, 1.03f, true }, { 1.0f, 0.985f, false }, { 1.0f, 0.97f, true },
    { -4.0f, -4.06f, false }, { -4.0f, -4.1f, true },
    // Clamped first: 10.1 is the speed held.
    { 10.0f, 10.1f, false }, { 1.0f, 20.0f, true }, { 10.0f, 9.85f, false },
    // Reaching, leaving and crossing zero.
    { 0.001f, 0.0f, true }, { 0.0f, 0.001f, true }, { 0.001f, -0.001f, true }, { 0.0f, 0.0f, false },
    { 1.0f, notANumber, false }, { 1.0f, infinity, false }
  };

  const char* id = m_id.c_str();
  startQuietly();
  std::uint64_t tick = 0;

  for (const auto& c : cases)
  {
    m_animator->setSpeed(c.from, ++tick, stepSeconds, 0.0f);
    static_cast<void>(BindingContext::takeComponentEdits());

    m_bindings.setSpeed(id, c.to);

    const float held = c.applies ? std::min(c.to, Animator::maxSpeed) : c.from;
    EXPECT_EQ(state().speed, held) << c.from << " to " << c.to;
    EXPECT_EQ(edits(), c.applies ? 1u : 0u) << c.from << " to " << c.to;
    EXPECT_EQ(state().sequence, 0);
  }
}

TEST_F(AnimatorBindingsTest, APhaseWithinAFiveHundredthOfTheCurrentOneIsIgnored)
{
  struct Case {
    float from;
    float to;
    bool loop;
    bool applies;
  };

  const Case cases[] = {
    { 0.5f, 0.501f, true, false }, { 0.5f, 0.503f, true, true }, { 0.5f, 0.499f, true, false },
    { 0.5f, 0.497f, true, true },
    // The shorter way round a loop, and the long way without one.
    { 0.999f, 0.0f, true, false }, { 0.999f, 0.0015f, true, true }, { 0.0005f, 0.9995f, true, false },
    { 0.999f, 0.0f, false, true },
    // Clamped first.
    { 1.0f, 2.0f, false, false }, { 0.5f, notANumber, true, false }, { 0.5f, infinity, true, false }
  };

  const char* id = m_id.c_str();
  m_animator->setClip(m_walk);
  startQuietly();
  std::uint64_t tick = 0;

  for (const auto& c : cases)
  {
    BindingContext::setTick(++tick);
    m_animator->setLoop(c.loop);
    m_animator->resetForStart(tick);
    // Set at this tick, so that the current phase is the start phase.
    m_animator->setPhase(c.from, 0.0f, tick);
    static_cast<void>(BindingContext::takeComponentEdits());

    m_bindings.setPhase(id, c.to, 0.125f);

    EXPECT_EQ(edits(), c.applies ? 1u : 0u) << c.from << " to " << c.to;
    EXPECT_EQ(state().blendSeconds, c.applies ? 0.125f : 0.0f) << c.from << " to " << c.to;
    EXPECT_EQ(state().sequence, 0);
  }
}

TEST_F(AnimatorBindingsTest, TheGettersAnswerForTheServersTick)
{
  const char* id = m_id.c_str();
  m_animator->setLoop(false);
  EXPECT_TRUE(play("walk"));

  BindingContext::setTick(clipTicks / 2);
  EXPECT_FLOAT_EQ(m_bindings.getPhase(id), 0.5f);
  EXPECT_FALSE(m_bindings.isFinished(id));

  BindingContext::setTick(clipTicks);
  EXPECT_EQ(m_bindings.getPhase(id), 1.0f);
  EXPECT_TRUE(m_bindings.isFinished(id));

  m_bindings.setPhase(id, 0.25f, 1.0f);
  EXPECT_EQ(m_bindings.getPhase(id), 0.25f);
  EXPECT_EQ(state().sequence, 1);
}

TEST_F(AnimatorBindingsTest, SetLoopKeepsThePhaseAndRecordsOnlyAChange)
{
  const char* id = m_id.c_str();
  EXPECT_TRUE(play("walk", 0.25f));
  static_cast<void>(BindingContext::takeComponentEdits());

  BindingContext::setTick(clipTicks / 2);
  m_bindings.setLoop(id, true);
  EXPECT_EQ(edits(), 0u);
  EXPECT_EQ(state().startTick, 0u);

  m_bindings.setLoop(id, false);
  EXPECT_EQ(edits(), 1u);
  EXPECT_FALSE(m_bindings.getLoop(id));
  EXPECT_FLOAT_EQ(m_bindings.getPhase(id), 0.5f);
  EXPECT_EQ(state().sequence, 1);
}

TEST_F(AnimatorBindingsTest, AClipStartedBackwardAndStoppedLoopingInTheSameTickPlaysThrough)
{
  const char* id = m_id.c_str();

  // Played by the script, then authored and started by the script's first call.
  for (const bool authored : { false, true })
  {
    SCOPED_TRACE(authored);
    BindingContext::setTick(0);

    if (authored)
    {
      m_animator->setClip(m_walk);
      m_animator->setSpeed(-1.0f);
      m_animator->resetForStart(0);
    }
    else
    {
      m_bindings.setSpeed(id, -1.0f);
      EXPECT_TRUE(play("walk"));
    }

    m_bindings.setLoop(id, false);
    EXPECT_EQ(state().startPhase, 1.0f);
    EXPECT_FALSE(m_bindings.isFinished(id));

    BindingContext::setTick(clipTicks / 2);
    EXPECT_NEAR(m_bindings.getPhase(id), 0.5f, 1e-6f);
    EXPECT_FALSE(m_animator->takeFinished(clipTicks / 2, stepSeconds, 1.0f));

    BindingContext::setTick(clipTicks);
    EXPECT_EQ(m_bindings.getPhase(id), 0.0f);
    EXPECT_TRUE(m_animator->takeFinished(clipTicks, stepSeconds, 1.0f));
    EXPECT_FALSE(m_animator->takeFinished(clipTicks + 1, stepSeconds, 1.0f));
  }
}

TEST_F(AnimatorBindingsTest, WithoutARegisteredClipNothingFinishesAndThePhaseIsZero)
{
  const char* id = m_id.c_str();
  m_animator->setLoop(false);
  m_animator->resetForStart(0);
  m_animator->play(newUuid(), 0.0f, 1.0f, 0);
  startQuietly();

  EXPECT_FALSE(m_bindings.isFinished(id));
  EXPECT_STREQ(m_bindings.getClipName(id), "");
  EXPECT_EQ(m_bindings.getPhase(id), 0.0f);

  m_bindings.stop(id, 0.0f);
  EXPECT_TRUE(state().clip.is_nil());
  EXPECT_EQ(m_bindings.getPhase(id), 0.0f);
}

TEST_F(AnimatorBindingsTest, WhatIsPlayedBeforeTheFirstTickSurvivesIt)
{
  m_animator->setClip(m_walk);
  m_animator->setSpeed(0.5f);
  m_animator->setLoop(false);
  AnimationSystem system;

  EXPECT_TRUE(play("run", 0.25f));
  const auto played = state();
  EXPECT_EQ(played.speed, 0.5f);
  EXPECT_FALSE(played.loop);

  EXPECT_TRUE(AnimationSystem::start(*m_scene.objectManager, 0).empty());
  EXPECT_TRUE(system.fixedUpdate(*m_scene.objectManager, m_registry, 1, stepSeconds).empty());
  EXPECT_EQ(state(), played);
}

TEST_F(AnimatorBindingsTest, WhatIsPlayedOnASpawnedObjectSurvivesTheSpawnAndItsFirstTick)
{
  const auto animator = std::make_shared<Animator>();
  animator->setClip(m_walk);
  const auto spawned = addAnimated("Spawned", m_model, animator);
  BindingContext::recordSpawn(spawned);
  BindingContext::setTick(7);

  EXPECT_TRUE(m_bindings.play(uuids::to_string(spawned->getUUID()).c_str(), "run", 0.25f, notANumber));
  const auto played = animator->getState();
  EXPECT_EQ(BindingContext::takeSpawned().size(), 1u);
  AnimationSystem system;
  static_cast<void>(system.fixedUpdate(*m_scene.objectManager, m_registry, 8, stepSeconds));

  EXPECT_EQ(animator->getState(), played);
  EXPECT_EQ(played.clip, m_run);
  EXPECT_EQ(played.startTick, 7u);
}

TEST_F(AnimatorBindingsTest, SpeedRampsInSmallStepsAddUpWithoutAMessageEveryTick)
{
  struct Ramp {
    float (*next)(float);
    float target;
  };
  const Ramp ramps[] = {
    { [](const float speed) { return speed + 0.5f * stepSeconds; }, 2.0f },
    { [](const float speed) { return speed * 0.99f; }, 0.366f },
    { [](const float speed) { return speed + (2.0f - speed) * 0.05f; }, 2.0f }
  };
  constexpr std::uint64_t ticks = 100;
  ASSERT_TRUE(play("walk"));

  for (const auto& ramp : ramps)
  {
    // A large change, so that each ramp sets out from 1.
    m_bindings.setSpeed(m_id.c_str(), 5.0f);
    m_bindings.setSpeed(m_id.c_str(), 1.0f);
    static_cast<void>(BindingContext::takeComponentEdits());

    std::size_t sent = 0;
    for (std::uint64_t tick = 1; tick <= ticks; ++tick)
    {
      BindingContext::setTick(tick);
      m_bindings.setSpeed(m_id.c_str(), ramp.next(m_bindings.getSpeed(m_id.c_str())));
      sent += edits();
    }

    const float asked = m_bindings.getSpeed(m_id.c_str());
    EXPECT_NEAR(asked, ramp.target, 0.02f * ramp.target) << ramp.target;
    EXPECT_NEAR(state().speed, asked, 0.02f * asked) << ramp.target;
    EXPECT_GT(sent, 0u) << ramp.target;
    EXPECT_LT(sent, ticks / 2) << ramp.target;
  }
}

TEST_F(AnimatorBindingsTest, TheAskedSpeedIsDroppedByAnAppliedChangeAStartOrAnUnpackAndCopied)
{
  const auto ask = [this] {
    m_bindings.setSpeed(m_id.c_str(), 1.01f);
    return m_animator->getRequestedSpeed().has_value();
  };
  ASSERT_TRUE(ask());
  EXPECT_EQ(m_bindings.getSpeed(m_id.c_str()), 1.01f);

  Animator copy;
  copy.continueFrom(*m_animator);
  EXPECT_EQ(copy.getRequestedSpeed(), m_animator->getRequestedSpeed());

  m_bindings.setSpeed(m_id.c_str(), 2.0f);
  EXPECT_FALSE(m_animator->getRequestedSpeed());
  EXPECT_EQ(m_bindings.getSpeed(m_id.c_str()), 2.0f);

  m_animator->requestSpeed(2.01f);
  m_animator->resetForStart(0);
  EXPECT_FALSE(m_animator->getRequestedSpeed());

  ASSERT_TRUE(ask());
  net::Message message(net::MessageType::stateDelta);
  m_animator->pack(message);
  net::MessageReader reader(message);
  static_cast<void>(reader.read<ComponentType>());
  m_animator->unpack(reader);
  EXPECT_FALSE(m_animator->getRequestedSpeed());
}

TEST_F(AnimatorBindingsTest, AClipAtSpeedZeroScrubsInStepsAsSmallAsAsked)
{
  ASSERT_TRUE(play("walk"));
  m_bindings.setSpeed(m_id.c_str(), 0.0f);
  static_cast<void>(BindingContext::takeComponentEdits());

  for (std::uint64_t tick = 1; tick <= 10; ++tick)
  {
    BindingContext::setTick(tick);
    const float phase = 0.0005f * static_cast<float>(tick);
    m_bindings.setPhase(m_id.c_str(), phase, 0.0f);
    EXPECT_EQ(edits(), 1u) << tick;
    EXPECT_EQ(state().startPhase, phase) << tick;
    m_bindings.setPhase(m_id.c_str(), phase, 0.0f);
    EXPECT_EQ(edits(), 0u) << tick;
  }

  // The same destination again does not restart a glide on its way there.
  m_bindings.setPhase(m_id.c_str(), 0.5f, 1.0f);
  EXPECT_EQ(edits(), 1u);
  BindingContext::setTick(20);
  m_bindings.setPhase(m_id.c_str(), 0.5f, 1.0f);
  EXPECT_EQ(edits(), 0u);
}

TEST_F(AnimatorBindingsTest, AStoppedSceneIsReadButNeitherStartedNorChanged)
{
  const auto animator = std::make_shared<Animator>();
  animator->setClip(m_walk);
  m_scene.objectManager->stop();
  const auto object = addAnimated("Squire", m_model, animator);
  const auto id = uuids::to_string(object->getUUID());
  const char* uuid = id.c_str();

  EXPECT_FALSE(m_bindings.play(uuid, "run", 0.0f, notANumber));
  EXPECT_FALSE(m_bindings.playClip(uuid, uuids::to_string(m_run).c_str(), 0.0f, notANumber));
  m_bindings.stop(uuid, 0.0f);
  m_bindings.setSpeed(uuid, 3.0f);
  m_bindings.setPhase(uuid, 0.5f, 0.0f);
  animator->setSpeed(-2.0f);
  animator->setLoop(false);
  EXPECT_EQ(m_bindings.getSpeed(uuid), -2.0f);
  EXPECT_STREQ(m_bindings.getClipName(uuid), "walk");
  EXPECT_EQ(m_bindings.getPhase(uuid), 1.0f);
  EXPECT_FALSE(m_bindings.isFinished(uuid));
  EXPECT_FALSE(m_bindings.getLoop(uuid));
  animator->setLoop(true);
  EXPECT_TRUE(m_bindings.getLoop(uuid));
  animator->setLoop(false);
  animator->setPlayOnStart(false);
  EXPECT_STREQ(m_bindings.getClipName(uuid), "");
  EXPECT_EQ(m_bindings.getPhase(uuid), 0.0f);
  animator->setPlayOnStart(true);
  EXPECT_TRUE(m_bindings.has(uuid));
  EXPECT_EQ(edits(), 0u);

  // As the author edits it before pressing Play.
  animator->setSpeed(2.0f);
  animator->setClip(m_run);
  m_scene.objectManager->start();
  static_cast<void>(AnimationSystem::start(*m_scene.objectManager, 0));

  EXPECT_EQ(animator->getState().clip, m_run);
  EXPECT_EQ(animator->getState().speed, 2.0f);
}

TEST_F(AnimatorBindingsTest, AnObjectSpawnedThisTickCanBeDriven)
{
  const ObjectManager::ScriptPassGuard pass(*m_scene.objectManager);
  const auto animator = std::make_shared<Animator>();
  const auto object = addAnimated("Ghost", m_model, animator);
  const auto id = uuids::to_string(object->getUUID());

  EXPECT_TRUE(m_bindings.play(id.c_str(), "run", 0.0f, notANumber));
  EXPECT_EQ(animator->getState().clip, m_run);
}
