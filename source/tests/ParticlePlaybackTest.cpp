#include <gtest/gtest.h>

#include "ParticleBridge.h"
#include "ParticlePlayback.h"
#include <objects/components/ParticleEmitter.h>
#include <scenes/SceneManager.h>

#include <limits>
#include <uuid.h>

namespace {
  uuids::uuid effectA()
  {
    return uuids::uuid::from_string("123e4567-e89b-12d3-a456-426614174000").value();
  }

  uuids::uuid effectB()
  {
    return uuids::uuid::from_string("223e4567-e89b-12d3-a456-426614174000").value();
  }

  ParticlePlaybackFrame runningFrame(const float delta = 0.5f)
  {
    ParticlePlaybackFrame frame;
    frame.sceneStatus = SceneStatus::running;
    frame.frameDelta = delta;
    return frame;
  }

  ParticlePlaybackFrame editorFrame(const bool selected, const bool previewEffects)
  {
    ParticlePlaybackFrame frame;
    frame.sceneStatus = SceneStatus::stopped;
    frame.frameDelta = 0.5f;
    frame.editor = true;
    frame.selected = selected;
    frame.previewEffects = previewEffects;
    return frame;
  }
}

TEST(ParticlePlaybackTest, RunningClientCreatesDrawsAndEmits)
{
  ParticleEmitter emitter;
  emitter.setEffect(effectA());
  emitter.setSpeed(2.0f);
  ParticlePlayback playback;

  EXPECT_FALSE(playback.hasInstance());
  const auto first = playback.step(emitter, runningFrame());
  EXPECT_TRUE(first.create);
  EXPECT_TRUE(first.draw);
  EXPECT_FALSE(first.restart);
  EXPECT_FALSE(first.destroy);
  ASSERT_TRUE(first.setEmitting.has_value());
  EXPECT_TRUE(*first.setEmitting);
  EXPECT_FLOAT_EQ(first.advance, 1.0f);
  EXPECT_TRUE(playback.hasInstance());

  const auto second = playback.step(emitter, runningFrame());
  EXPECT_FALSE(second.create);
  EXPECT_TRUE(second.draw);
  EXPECT_FALSE(second.setEmitting.has_value());
}

TEST(ParticlePlaybackTest, ZeroSpeedStillDrawsWithZeroAdvance)
{
  ParticleEmitter emitter;
  emitter.setEffect(effectA());
  ParticlePlayback playback;
  EXPECT_FLOAT_EQ(playback.step(emitter, runningFrame()).advance, 0.5f);

  emitter.setSpeed(0.0f);
  const auto actions = playback.step(emitter, runningFrame());
  EXPECT_TRUE(actions.draw);
  EXPECT_FLOAT_EQ(actions.advance, 0.0f);
}

TEST(ParticlePlaybackTest, FirstSightingNeverRestartsAndLaterBumpRestartsOnce)
{
  ParticleEmitter emitter;
  emitter.setEffect(effectA());
  emitter.setRestartSequence(5);
  ParticlePlayback playback;

  EXPECT_FALSE(playback.step(emitter, runningFrame()).restart);
  EXPECT_FALSE(playback.step(emitter, runningFrame()).restart);

  emitter.restart();
  EXPECT_TRUE(playback.step(emitter, runningFrame()).restart);
  EXPECT_FALSE(playback.step(emitter, runningFrame()).restart);
}

TEST(ParticlePlaybackTest, EmittingChangesAreSentOnce)
{
  ParticleEmitter emitter;
  emitter.setEffect(effectA());
  ParticlePlayback playback;
  EXPECT_TRUE(playback.step(emitter, runningFrame()).setEmitting.has_value());

  emitter.setPlaying(false);
  const auto off = playback.step(emitter, runningFrame());
  ASSERT_TRUE(off.setEmitting.has_value());
  EXPECT_FALSE(*off.setEmitting);
  EXPECT_FALSE(playback.step(emitter, runningFrame()).setEmitting.has_value());

  emitter.setPlaying(true);
  const auto on = playback.step(emitter, runningFrame());
  ASSERT_TRUE(on.setEmitting.has_value());
  EXPECT_TRUE(*on.setEmitting);
}

TEST(ParticlePlaybackTest, PausedFreezesButStillDraws)
{
  ParticleEmitter emitter;
  emitter.setEffect(effectA());
  ParticlePlayback playback;
  EXPECT_FLOAT_EQ(playback.step(emitter, runningFrame()).advance, 0.5f);

  auto frame = runningFrame();
  frame.sceneStatus = SceneStatus::paused;
  const auto actions = playback.step(emitter, frame);
  EXPECT_FLOAT_EQ(actions.advance, 0.0f);
  EXPECT_TRUE(actions.draw);
  EXPECT_FALSE(actions.destroy);
  EXPECT_FALSE(actions.restart);
}

TEST(ParticlePlaybackTest, StoppedClientDestroysOnceAndDrawsNothing)
{
  ParticleEmitter emitter;
  emitter.setEffect(effectA());
  ParticlePlayback playback;
  EXPECT_TRUE(playback.step(emitter, runningFrame()).draw);

  ParticlePlaybackFrame stopped;
  stopped.frameDelta = 0.5f;
  const auto first = playback.step(emitter, stopped);
  EXPECT_TRUE(first.destroy);
  EXPECT_FALSE(first.draw);
  EXPECT_FALSE(playback.hasInstance());

  const auto second = playback.step(emitter, stopped);
  EXPECT_FALSE(second.destroy);
  EXPECT_FALSE(second.draw);
  EXPECT_FALSE(second.create);
}

TEST(ParticlePlaybackTest, PreviewOffPlaysOnlySelectedEvenWhenNotPlaying)
{
  ParticleEmitter emitter;
  emitter.setEffect(effectA());
  emitter.setPlaying(false);
  ParticlePlayback selected;
  ParticlePlayback other;

  const auto actions = selected.step(emitter, editorFrame(true, false));
  EXPECT_TRUE(actions.create);
  EXPECT_TRUE(actions.draw);
  ASSERT_TRUE(actions.setEmitting.has_value());
  EXPECT_TRUE(*actions.setEmitting);

  const auto unselected = other.step(emitter, editorFrame(false, false));
  EXPECT_FALSE(unselected.draw);
  EXPECT_FALSE(unselected.create);

  const auto deselected = selected.step(emitter, editorFrame(false, false));
  EXPECT_TRUE(deselected.destroy);
  EXPECT_FALSE(deselected.draw);
}

TEST(ParticlePlaybackTest, TheBridgeFrameCarriesTheContextAndTheOverrideOnlyForTheTarget)
{
  const auto target = uuids::uuid::from_string("11111111-1111-4111-8111-111111111111").value();
  const auto other = uuids::uuid::from_string("22222222-2222-4222-8222-222222222222").value();

  ParticleFrameContext context;
  context.sceneStatus = SceneStatus::running;
  context.editor = true;
  context.previewEffects = true;
  context.preview.paused = true;
  context.preview.speed = 2.5f;
  context.preview.restartRequested = true;
  context.previewTarget = target;

  const auto targeted = particlePlaybackFrame(context, target, false);

  EXPECT_EQ(targeted.sceneStatus, SceneStatus::running);
  EXPECT_TRUE(targeted.editor);
  EXPECT_TRUE(targeted.previewEffects);
  EXPECT_TRUE(targeted.selected);
  EXPECT_TRUE(targeted.preview.paused);
  EXPECT_FLOAT_EQ(targeted.preview.speed, 2.5f);
  EXPECT_TRUE(targeted.preview.restartRequested);

  const auto highlighted = particlePlaybackFrame(context, other, true);
  EXPECT_TRUE(highlighted.selected);
  EXPECT_FALSE(highlighted.preview.paused);
  EXPECT_FLOAT_EQ(highlighted.preview.speed, 1.0f);
  EXPECT_FALSE(highlighted.preview.restartRequested);

  const auto neither = particlePlaybackFrame(context, other, false);
  EXPECT_FALSE(neither.selected);
  EXPECT_FALSE(neither.preview.paused);

  const auto noTarget = particlePlaybackFrame(ParticleFrameContext{}, target, false);
  EXPECT_FALSE(noTarget.selected);
  EXPECT_FALSE(noTarget.preview.restartRequested);
}

TEST(ParticlePlaybackTest, ALayerIsFinishedOnlyWhenNonLoopingPastItsDurationWithNothingAlive)
{
  EXPECT_TRUE(particleLayerFinished(false, 2.0f, 2.5f, 0));
  EXPECT_TRUE(particleLayerFinished(false, 2.0f, 2.0f, 0));
  EXPECT_FALSE(particleLayerFinished(true, 2.0f, 2.5f, 0));
  EXPECT_FALSE(particleLayerFinished(false, 2.0f, 1.5f, 0));
  EXPECT_FALSE(particleLayerFinished(false, 2.0f, 2.5f, 3));
}

TEST(ParticlePlaybackTest, PreviewOnPlaysUnselectedLoopingButNotOneShots)
{
  ParticleEmitter emitter;
  emitter.setEffect(effectA());
  ParticlePlayback looping;
  ParticlePlayback oneShot;

  EXPECT_TRUE(looping.step(emitter, editorFrame(false, true)).draw);

  auto frame = editorFrame(false, true);
  frame.effectLooping = false;
  EXPECT_FALSE(oneShot.step(emitter, frame).draw);

  frame.selected = true;
  EXPECT_TRUE(oneShot.step(emitter, frame).draw);
}

TEST(ParticlePlaybackTest, FinishedSelectedOneShotRestartsAfterOneSecond)
{
  ParticleEmitter emitter;
  emitter.setEffect(effectA());
  emitter.setSpeed(4.0f);
  ParticlePlayback playback;

  auto frame = editorFrame(true, false);
  frame.effectLooping = false;
  frame.frameDelta = 0.4f;
  EXPECT_FALSE(playback.step(emitter, frame).restart);

  frame.finished = true;
  EXPECT_FALSE(playback.step(emitter, frame).restart);
  EXPECT_FALSE(playback.step(emitter, frame).restart);
  frame.frameDelta = 0.3f;
  EXPECT_TRUE(playback.step(emitter, frame).restart);
  EXPECT_FALSE(playback.step(emitter, frame).restart);
}

TEST(ParticlePlaybackTest, FinishedCountResetsWhenNoLongerFinished)
{
  ParticleEmitter emitter;
  emitter.setEffect(effectA());
  ParticlePlayback playback;

  auto frame = editorFrame(true, false);
  frame.effectLooping = false;
  frame.frameDelta = 0.6f;
  EXPECT_FALSE(playback.step(emitter, frame).restart);
  frame.finished = true;
  EXPECT_FALSE(playback.step(emitter, frame).restart);
  frame.finished = false;
  EXPECT_FALSE(playback.step(emitter, frame).restart);
  frame.finished = true;
  EXPECT_FALSE(playback.step(emitter, frame).restart);
  EXPECT_TRUE(playback.step(emitter, frame).restart);
}

TEST(ParticlePlaybackTest, PreviewOverrideAppliesToSelectedEditorOnly)
{
  ParticleEmitter emitter;
  emitter.setEffect(effectA());
  ParticlePlayback playback;
  auto frame = editorFrame(true, false);
  EXPECT_FLOAT_EQ(playback.step(emitter, frame).advance, 0.5f);

  frame.preview.speed = 0.5f;
  EXPECT_FLOAT_EQ(playback.step(emitter, frame).advance, 0.25f);

  frame.preview.paused = true;
  EXPECT_FLOAT_EQ(playback.step(emitter, frame).advance, 0.0f);

  frame.preview.paused = false;
  frame.preview.restartRequested = true;
  EXPECT_TRUE(playback.step(emitter, frame).restart);

  ParticlePlayback unselected;
  auto other = editorFrame(false, true);
  other.preview = frame.preview;
  other.preview.paused = true;
  (void)unselected.step(emitter, other);
  const auto ignored = unselected.step(emitter, other);
  EXPECT_FLOAT_EQ(ignored.advance, 0.5f);
  EXPECT_FALSE(ignored.restart);

  ParticlePlayback client;
  auto running = runningFrame();
  running.selected = true;
  running.preview = frame.preview;
  running.preview.paused = true;
  (void)client.step(emitter, running);
  const auto clientActions = client.step(emitter, running);
  EXPECT_FLOAT_EQ(clientActions.advance, 0.5f);
  EXPECT_FALSE(clientActions.restart);
}

TEST(ParticlePlaybackTest, SceneStatusTransitionRestartsOnce)
{
  ParticleEmitter emitter;
  emitter.setEffect(effectA());
  ParticlePlayback playback;
  EXPECT_TRUE(playback.step(emitter, editorFrame(true, false)).create);
  EXPECT_FALSE(playback.step(emitter, editorFrame(true, false)).restart);

  auto running = editorFrame(true, false);
  running.sceneStatus = SceneStatus::running;
  EXPECT_TRUE(playback.step(emitter, running).restart);
  EXPECT_FALSE(playback.step(emitter, running).restart);

  EXPECT_TRUE(playback.step(emitter, editorFrame(true, false)).restart);
  EXPECT_FALSE(playback.step(emitter, editorFrame(true, false)).restart);
}

TEST(ParticlePlaybackTest, TransitionWithSequenceBumpRestartsOnce)
{
  ParticleEmitter emitter;
  emitter.setEffect(effectA());
  ParticlePlayback playback;
  EXPECT_TRUE(playback.step(emitter, editorFrame(true, false)).create);

  emitter.restart();
  auto running = editorFrame(true, false);
  running.sceneStatus = SceneStatus::running;
  EXPECT_TRUE(playback.step(emitter, running).restart);
  EXPECT_FALSE(playback.step(emitter, running).restart);
}

TEST(ParticlePlaybackTest, EffectSwapRecreatesInOneFrame)
{
  ParticleEmitter emitter;
  emitter.setEffect(effectA());
  ParticlePlayback playback;
  EXPECT_TRUE(playback.step(emitter, runningFrame()).create);

  emitter.setEffect(effectB());
  const auto swapped = playback.step(emitter, runningFrame());
  EXPECT_TRUE(swapped.destroy);
  EXPECT_TRUE(swapped.create);
  EXPECT_TRUE(swapped.draw);
  EXPECT_TRUE(swapped.setEmitting.has_value());
  EXPECT_TRUE(playback.hasInstance());

  const auto steady = playback.step(emitter, runningFrame());
  EXPECT_FALSE(steady.destroy);
  EXPECT_FALSE(steady.create);
}

TEST(ParticlePlaybackTest, NilEffectOrUnloadedEffectDestroys)
{
  ParticleEmitter emitter;
  emitter.setEffect(effectA());
  ParticlePlayback playback;
  EXPECT_TRUE(playback.step(emitter, runningFrame()).draw);

  auto unloaded = runningFrame();
  unloaded.effectLoaded = false;
  const auto lost = playback.step(emitter, unloaded);
  EXPECT_TRUE(lost.destroy);
  EXPECT_FALSE(lost.draw);

  EXPECT_TRUE(playback.step(emitter, runningFrame()).create);
  emitter.setEffect(uuids::uuid{});
  const auto cleared = playback.step(emitter, runningFrame());
  EXPECT_TRUE(cleared.destroy);
  EXPECT_FALSE(cleared.draw);
  EXPECT_FALSE(playback.hasInstance());
}

TEST(ParticlePlaybackTest, BadFrameDeltaAdvancesNothing)
{
  ParticleEmitter emitter;
  emitter.setEffect(effectA());
  ParticlePlayback playback;
  EXPECT_FLOAT_EQ(playback.step(emitter, runningFrame(0.5f)).advance, 0.5f);

  for (const float bad : {-1.0f, std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity()})
  {
    const auto actions = playback.step(emitter, runningFrame(bad));
    EXPECT_FLOAT_EQ(actions.advance, 0.0f);
    EXPECT_TRUE(actions.draw);
  }
}

TEST(ParticlePlaybackTest, RestartResendsEmittingWhenNotPlaying)
{
  ParticleEmitter emitter;
  emitter.setEffect(effectA());
  emitter.setPlaying(false);
  ParticlePlayback playback;
  EXPECT_TRUE(playback.step(emitter, runningFrame()).create);
  EXPECT_FALSE(playback.step(emitter, runningFrame()).setEmitting.has_value());

  emitter.restart();
  const auto bumped = playback.step(emitter, runningFrame());
  EXPECT_TRUE(bumped.restart);
  ASSERT_TRUE(bumped.setEmitting.has_value());
  EXPECT_FALSE(*bumped.setEmitting);
  EXPECT_FALSE(playback.step(emitter, runningFrame()).setEmitting.has_value());
}

TEST(ParticlePlaybackTest, TransitionRestartResendsEmitting)
{
  ParticleEmitter emitter;
  emitter.setEffect(effectA());
  emitter.setPlaying(false);
  ParticlePlayback playback;
  EXPECT_TRUE(playback.step(emitter, editorFrame(true, false)).create);

  auto running = editorFrame(true, false);
  running.sceneStatus = SceneStatus::running;
  const auto toRunning = playback.step(emitter, running);
  EXPECT_TRUE(toRunning.restart);
  ASSERT_TRUE(toRunning.setEmitting.has_value());
  EXPECT_FALSE(*toRunning.setEmitting);

  const auto toStopped = playback.step(emitter, editorFrame(true, false));
  EXPECT_TRUE(toStopped.restart);
  ASSERT_TRUE(toStopped.setEmitting.has_value());
  EXPECT_TRUE(*toStopped.setEmitting);
}

TEST(ParticlePlaybackTest, PausingAndResumingDoesNotRestart)
{
  ParticleEmitter emitter;
  emitter.setEffect(effectA());
  ParticlePlayback playback;
  EXPECT_TRUE(playback.step(emitter, runningFrame()).create);

  auto paused = runningFrame();
  paused.sceneStatus = SceneStatus::paused;
  const auto pausedActions = playback.step(emitter, paused);
  EXPECT_FALSE(pausedActions.restart);
  EXPECT_TRUE(pausedActions.draw);

  const auto resumed = playback.step(emitter, runningFrame());
  EXPECT_FALSE(resumed.restart);
  EXPECT_TRUE(resumed.draw);
  EXPECT_FLOAT_EQ(resumed.advance, 0.5f);
}

TEST(ParticlePlaybackTest, ReplayOnlyAppliesToStoppedEditorOneShots)
{
  ParticleEmitter emitter;
  emitter.setEffect(effectA());

  ParticlePlayback running;
  auto runningFinished = editorFrame(true, false);
  runningFinished.sceneStatus = SceneStatus::running;
  runningFinished.effectLooping = false;
  runningFinished.finished = true;
  EXPECT_TRUE(running.step(emitter, runningFinished).create);
  for (int i = 0; i < 4; ++i)
  {
    EXPECT_FALSE(running.step(emitter, runningFinished).restart);
  }

  ParticlePlayback looping;
  auto loopingFinished = editorFrame(true, false);
  loopingFinished.finished = true;
  EXPECT_TRUE(looping.step(emitter, loopingFinished).create);
  for (int i = 0; i < 4; ++i)
  {
    EXPECT_FALSE(looping.step(emitter, loopingFinished).restart);
  }

  ParticlePlayback control;
  auto oneShot = loopingFinished;
  oneShot.effectLooping = false;
  EXPECT_TRUE(control.step(emitter, oneShot).create);
  EXPECT_FALSE(control.step(emitter, oneShot).restart);
  EXPECT_TRUE(control.step(emitter, oneShot).restart);
}

TEST(ParticlePlaybackTest, OtherRestartsResetTheReplayCount)
{
  ParticleEmitter emitter;
  emitter.setEffect(effectA());
  ParticlePlayback playback;

  auto frame = editorFrame(true, false);
  frame.effectLooping = false;
  frame.finished = true;
  frame.frameDelta = 0.75f;
  EXPECT_TRUE(playback.step(emitter, frame).create);
  EXPECT_FALSE(playback.step(emitter, frame).restart);

  emitter.restart();
  EXPECT_TRUE(playback.step(emitter, frame).restart);
  frame.frameDelta = 0.5f;
  EXPECT_FALSE(playback.step(emitter, frame).restart);
  EXPECT_TRUE(playback.step(emitter, frame).restart);

  frame.frameDelta = 0.75f;
  EXPECT_FALSE(playback.step(emitter, frame).restart);
  frame.preview.restartRequested = true;
  EXPECT_TRUE(playback.step(emitter, frame).restart);
  frame.preview.restartRequested = false;
  frame.frameDelta = 0.5f;
  EXPECT_FALSE(playback.step(emitter, frame).restart);
  EXPECT_TRUE(playback.step(emitter, frame).restart);
}

TEST(ParticlePlaybackTest, ReplayFiresAtExactlyOneSecond)
{
  ParticleEmitter emitter;
  emitter.setEffect(effectA());
  ParticlePlayback playback;

  auto frame = editorFrame(true, false);
  frame.effectLooping = false;
  frame.finished = true;
  EXPECT_TRUE(playback.step(emitter, frame).create);
  EXPECT_FALSE(playback.step(emitter, frame).restart);
  EXPECT_TRUE(playback.step(emitter, frame).restart);
}

TEST(ParticlePlaybackTest, APausedPreviewHoldsTheReplayGap)
{
  ParticleEmitter emitter;
  emitter.setEffect(effectA());
  ParticlePlayback playback;

  auto frame = editorFrame(true, false);
  frame.effectLooping = false;
  frame.finished = true;
  EXPECT_TRUE(playback.step(emitter, frame).create);
  EXPECT_FALSE(playback.step(emitter, frame).restart);

  frame.preview.paused = true;
  for (int i = 0; i < 6; ++i)
  {
    EXPECT_FALSE(playback.step(emitter, frame).restart);
  }

  frame.preview.paused = false;
  EXPECT_TRUE(playback.step(emitter, frame).restart);
}

TEST(ParticlePlaybackTest, NonFinitePreviewSpeedAdvancesNothing)
{
  ParticleEmitter emitter;
  emitter.setEffect(effectA());
  ParticlePlayback playback;

  auto frame = editorFrame(true, false);
  EXPECT_FLOAT_EQ(playback.step(emitter, frame).advance, 0.5f);

  for (const float bad : {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), -2.0f})
  {
    frame.preview.speed = bad;
    const auto actions = playback.step(emitter, frame);
    EXPECT_FLOAT_EQ(actions.advance, 0.0f);
    EXPECT_TRUE(actions.draw);
  }
}

TEST(ParticlePlaybackTest, TheIsolatedFrameLooksLikeASelectedEmitterInTheStoppedEditor)
{
  ParticlePreviewOverride preview;
  preview.paused = true;
  preview.speed = 2.0f;

  const auto frame = isolatedParticlePlaybackFrame(preview);

  EXPECT_EQ(frame.sceneStatus, SceneStatus::stopped);
  EXPECT_TRUE(frame.editor);
  EXPECT_TRUE(frame.previewEffects);
  EXPECT_TRUE(frame.selected);
  EXPECT_TRUE(frame.preview.paused);
  EXPECT_FLOAT_EQ(frame.preview.speed, 2.0f);
}

TEST(ParticlePlaybackTest, AnIsolatedLoopingEffectIsDrawnAndAdvancesWhateverTheSceneDoes)
{
  ParticleEmitter emitter;
  emitter.setEffect(effectA());
  ParticlePlayback playback;

  auto frame = isolatedParticlePlaybackFrame({});
  frame.frameDelta = 0.5f;

  const auto first = playback.step(emitter, frame);
  EXPECT_TRUE(first.create);
  EXPECT_TRUE(first.draw);
  EXPECT_FLOAT_EQ(first.advance, 0.5f);

  const auto second = playback.step(emitter, frame);
  EXPECT_TRUE(second.draw);
  EXPECT_FALSE(second.destroy);
  EXPECT_FLOAT_EQ(second.advance, 0.5f);

  // Contrast: a plain frame of a paused scene freezes the same emitter.
  ParticlePlayback scenePlayback;
  auto scene = runningFrame();
  EXPECT_TRUE(scenePlayback.step(emitter, scene).create);
  scene.sceneStatus = SceneStatus::paused;
  const auto frozen = scenePlayback.step(emitter, scene);
  EXPECT_TRUE(frozen.draw);
  EXPECT_FLOAT_EQ(frozen.advance, 0.0f);
}

TEST(ParticlePlaybackTest, AnIsolatedFinishedOneShotReplaysAfterTheDelay)
{
  ParticleEmitter emitter;
  emitter.setEffect(effectA());
  ParticlePlayback playback;

  auto frame = isolatedParticlePlaybackFrame({});
  frame.frameDelta = 0.5f;
  frame.effectLooping = false;
  frame.finished = true;

  EXPECT_TRUE(playback.step(emitter, frame).create);
  EXPECT_FALSE(playback.step(emitter, frame).restart);
  EXPECT_TRUE(playback.step(emitter, frame).restart);
}

TEST(ParticlePlaybackTest, TheIsolatedPreviewPausesScalesAndRestarts)
{
  ParticleEmitter emitter;
  emitter.setEffect(effectA());
  ParticlePlayback playback;

  ParticlePreviewOverride preview;
  auto frame = isolatedParticlePlaybackFrame(preview);
  frame.frameDelta = 0.5f;
  EXPECT_TRUE(playback.step(emitter, frame).create);
  EXPECT_FLOAT_EQ(playback.step(emitter, frame).advance, 0.5f);

  preview.speed = 2.0f;
  frame = isolatedParticlePlaybackFrame(preview);
  frame.frameDelta = 0.5f;
  EXPECT_FLOAT_EQ(playback.step(emitter, frame).advance, 1.0f);

  preview.paused = true;
  frame = isolatedParticlePlaybackFrame(preview);
  frame.frameDelta = 0.5f;
  const auto paused = playback.step(emitter, frame);
  EXPECT_TRUE(paused.draw);
  EXPECT_FLOAT_EQ(paused.advance, 0.0f);

  preview.paused = false;
  preview.restartRequested = true;
  frame = isolatedParticlePlaybackFrame(preview);
  frame.frameDelta = 0.5f;
  EXPECT_TRUE(playback.step(emitter, frame).restart);

  preview.restartRequested = false;
  frame = isolatedParticlePlaybackFrame(preview);
  frame.frameDelta = 0.5f;
  EXPECT_FALSE(playback.step(emitter, frame).restart);
}

TEST(ParticlePlaybackTest, ANilIsolatedEffectDestroysTheInstance)
{
  ParticleEmitter emitter;
  emitter.setEffect(effectA());
  ParticlePlayback playback;

  auto frame = isolatedParticlePlaybackFrame({});
  frame.frameDelta = 0.5f;
  EXPECT_TRUE(playback.step(emitter, frame).create);
  EXPECT_TRUE(playback.hasInstance());

  emitter.setEffect(uuids::uuid{});
  const auto actions = playback.step(emitter, frame);

  EXPECT_TRUE(actions.destroy);
  EXPECT_FALSE(actions.draw);
  EXPECT_FALSE(playback.hasInstance());
}

TEST(ParticlePlaybackTest, TheDistanceLimitIsMeasuredFromTheCamera)
{
  const glm::vec3 camera(10.0f, 0.0f, 0.0f);

  EXPECT_TRUE(beyondParticleDistance(glm::vec3(31.0f, 0.0f, 0.0f), camera, 20.0f));
  EXPECT_FALSE(beyondParticleDistance(glm::vec3(29.0f, 0.0f, 0.0f), camera, 20.0f));
  EXPECT_FALSE(beyondParticleDistance(glm::vec3(1e6f, 0.0f, 0.0f), camera, 0.0f));
  EXPECT_FALSE(beyondParticleDistance(glm::vec3(std::numeric_limits<float>::quiet_NaN()), camera, 20.0f));
}

TEST(ParticlePlaybackTest, AnAmountOfZeroDropsEveryParticle)
{
  EXPECT_TRUE(dropsEveryParticle(0.0f));
  EXPECT_FALSE(dropsEveryParticle(0.25f));
  EXPECT_FALSE(dropsEveryParticle(1.0f));
}

TEST(ParticlePlaybackTest, OnlyALoopingEffectFreezesPastTheDistance)
{
  EXPECT_TRUE(cullByParticleDistance(true, true).frozen);
  EXPECT_FALSE(cullByParticleDistance(true, false).frozen);
  EXPECT_FALSE(cullByParticleDistance(false, true).frozen);
  EXPECT_FALSE(cullByParticleDistance(false, false).frozen);
}

TEST(ParticlePlaybackTest, EveryEffectPastTheDistanceIsHidden)
{
  EXPECT_TRUE(cullByParticleDistance(true, true).hidden);
  EXPECT_TRUE(cullByParticleDistance(true, false).hidden);
  EXPECT_FALSE(cullByParticleDistance(false, true).hidden);
  EXPECT_FALSE(cullByParticleDistance(false, false).hidden);
}

TEST(ParticlePlaybackTest, AFrozenEmitterStandsStillAndResumes)
{
  ParticleEmitter emitter;
  emitter.setEffect(effectA());
  ParticlePlayback playback;

  auto frozen = runningFrame();
  frozen.frozen = true;

  const auto first = playback.step(emitter, frozen);
  EXPECT_TRUE(first.create);
  EXPECT_FALSE(first.draw);
  EXPECT_FLOAT_EQ(first.advance, 0.0f);

  const auto near = playback.step(emitter, runningFrame());
  EXPECT_FALSE(near.create);
  EXPECT_FALSE(near.restart);
  EXPECT_TRUE(near.draw);
  EXPECT_FLOAT_EQ(near.advance, 0.5f);

  const auto again = playback.step(emitter, frozen);
  EXPECT_FALSE(again.destroy);
  EXPECT_FALSE(again.draw);
  EXPECT_FLOAT_EQ(again.advance, 0.0f);
}
