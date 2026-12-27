#include <gtest/gtest.h>

#include <ScenePreviewControl.h>

#include "NewUuid.h"

#include <assets/AssetRegistry.h>
#include <assets/ScriptClassAssets.h>
#include <limits>
#include <optional>
#include <string>
#include <vector>

namespace {
  using Overlay = ScenePreviewControl::Overlay;

  const auto sceneUUID = newUuid();

  [[nodiscard]] ScenePreviewAnswer answerFor(const ScenePreviewResult result, const float time = 0.3f,
                                             const std::string& className = "DayNightCycle")
  {
    return { .scene = sceneUUID, .className = className, .result = result, .time = time };
  }

  [[nodiscard]] ScenePreviewControl turnedOn()
  {
    ScenePreviewControl control;
    static_cast<void>(control.turnOn(sceneUUID, "DayNightCycle"));
    return control;
  }

  [[nodiscard]] ScenePreviewControl::Facts goodFacts()
  {
    return { .currentScene = sceneUUID, .stopped = true, .previewable = true, .editable = true };
  }

  void expectOff(const ScenePreviewControl::Outcome& outcome)
  {
    ASSERT_TRUE(outcome.request);
    EXPECT_FALSE(outcome.request->on);
    EXPECT_EQ(outcome.request->scene, sceneUUID);
    EXPECT_FALSE(outcome.request->time);
  }
}

TEST(ScenePreviewControl, StartsOff)
{
  const ScenePreviewControl control;

  EXPECT_FALSE(control.active());
  EXPECT_FALSE(control.isOn(sceneUUID, "DayNightCycle"));
}

TEST(ScenePreviewControl, TurningOnAsksWithoutATimeAndStartsFromAnEmptyOverlay)
{
  ScenePreviewControl control;

  const auto outcome = control.turnOn(sceneUUID, "DayNightCycle");

  ASSERT_TRUE(outcome.request);
  EXPECT_TRUE(outcome.request->on);
  EXPECT_EQ(outcome.request->scene, sceneUUID);
  EXPECT_EQ(outcome.request->className, "DayNightCycle");
  EXPECT_FALSE(outcome.request->time);
  EXPECT_EQ(outcome.overlay, Overlay::clear);
  EXPECT_TRUE(control.isOn(sceneUUID, "DayNightCycle"));
}

TEST(ScenePreviewControl, TurningAnotherClassOnReplacesThePreview)
{
  auto control = turnedOn();
  static_cast<void>(control.setTime(0.9f));

  const auto outcome = control.turnOn(sceneUUID, "Weather");

  ASSERT_TRUE(outcome.request);
  EXPECT_EQ(outcome.request->className, "Weather");
  EXPECT_FALSE(outcome.request->time);
  EXPECT_EQ(outcome.overlay, Overlay::clear);
  EXPECT_FALSE(control.isOn(sceneUUID, "DayNightCycle"));
}

TEST(ScenePreviewControl, TurningOnTheActivePreviewAgainDoesNothing)
{
  auto control = turnedOn();

  const auto outcome = control.turnOn(sceneUUID, "DayNightCycle");

  EXPECT_FALSE(outcome.request);
  EXPECT_EQ(outcome.overlay, Overlay::keep);
}

TEST(ScenePreviewControl, TheSliderStartsFromTheAnswersTime)
{
  auto control = turnedOn();

  static_cast<void>(control.handle(answerFor(ScenePreviewResult::shown, 0.3f)));
  EXPECT_FLOAT_EQ(control.time(), 0.3f);

  static_cast<void>(control.handle(answerFor(ScenePreviewResult::shown, 0.4f)));
  EXPECT_FLOAT_EQ(control.time(), 0.4f);
}

TEST(ScenePreviewControl, ASetTimeIsSentAndNotPulledBackByAnswers)
{
  auto control = turnedOn();

  const auto outcome = control.setTime(0.75f);
  ASSERT_TRUE(outcome.request);
  EXPECT_TRUE(outcome.request->on);
  ASSERT_TRUE(outcome.request->time);
  EXPECT_FLOAT_EQ(*outcome.request->time, 0.75f);
  EXPECT_EQ(outcome.overlay, Overlay::keep);

  static_cast<void>(control.handle(answerFor(ScenePreviewResult::shown, 0.3f)));

  EXPECT_FLOAT_EQ(control.time(), 0.75f);
}

TEST(ScenePreviewControl, TimeIsClampedAndNonFiniteValuesAreRefused)
{
  auto control = turnedOn();

  EXPECT_FLOAT_EQ(*control.setTime(3.0f).request->time, 1.0f);
  EXPECT_FLOAT_EQ(*control.setTime(-1.0f).request->time, 0.0f);
  EXPECT_FALSE(control.setTime(std::numeric_limits<float>::quiet_NaN()).request);
  EXPECT_FALSE(control.setTime(std::numeric_limits<float>::infinity()).request);
  EXPECT_FLOAT_EQ(control.time(), 0.0f);
}

TEST(ScenePreviewControl, ATimeWhileOffSendsNothing)
{
  ScenePreviewControl control;

  EXPECT_FALSE(control.setTime(0.5f).request);
  EXPECT_FALSE(control.active());
}

TEST(ScenePreviewControl, TurningOffSendsOffAndClearsAtOnce)
{
  auto control = turnedOn();
  static_cast<void>(control.setTime(0.5f));

  const auto outcome = control.turnOff();

  expectOff(outcome);
  EXPECT_EQ(outcome.overlay, Overlay::clear);
  EXPECT_FALSE(control.active());
  EXPECT_FALSE(control.turnOff().request);
}

TEST(ScenePreviewControl, AShownAnswerForTheActivePreviewReplacesTheOverlay)
{
  auto control = turnedOn();

  const auto outcome = control.handle(answerFor(ScenePreviewResult::shown));

  EXPECT_EQ(outcome.overlay, Overlay::replace);
  EXPECT_FALSE(outcome.request);
}

TEST(ScenePreviewControl, AFailureKeepsItOnShowsItAndDropsTheStaleValues)
{
  auto control = turnedOn();
  static_cast<void>(control.handle(answerFor(ScenePreviewResult::shown)));

  const auto outcome = control.handle(answerFor(ScenePreviewResult::failed));

  EXPECT_EQ(outcome.overlay, Overlay::clear);
  EXPECT_FALSE(outcome.request);
  EXPECT_TRUE(control.active());
  EXPECT_TRUE(control.failed());

  EXPECT_EQ(control.handle(answerFor(ScenePreviewResult::shown)).overlay, Overlay::replace);
  EXPECT_FALSE(control.failed());
}

TEST(ScenePreviewControl, AShownAnswerWhileOffIsIgnoredAndAnswersWithOff)
{
  ScenePreviewControl control;

  const auto outcome = control.handle(answerFor(ScenePreviewResult::shown));

  expectOff(outcome);
  EXPECT_EQ(outcome.request->className, "DayNightCycle");
  EXPECT_EQ(outcome.overlay, Overlay::keep);
  EXPECT_FALSE(control.active());
}

TEST(ScenePreviewControl, AShownAnswerForSomethingElseIsIgnored)
{
  auto control = turnedOn();

  const auto otherClass = control.handle(answerFor(ScenePreviewResult::shown, 0.9f, "Weather"));
  auto otherScene = answerFor(ScenePreviewResult::shown, 0.9f);
  otherScene.scene = newUuid();
  const auto elsewhere = control.handle(otherScene);

  for (const auto& outcome : { otherClass, elsewhere })
  {
    EXPECT_FALSE(outcome.request);
    EXPECT_EQ(outcome.overlay, Overlay::keep);
  }
  EXPECT_FLOAT_EQ(control.time(), 0.0f);
}

TEST(ScenePreviewControl, EndedTurnsTheActivePreviewOffAndSaysSo)
{
  auto control = turnedOn();

  const auto outcome = control.handle(answerFor(ScenePreviewResult::ended));

  expectOff(outcome);
  EXPECT_EQ(outcome.overlay, Overlay::clear);
  EXPECT_FALSE(control.active());
}

TEST(ScenePreviewControl, EndedOrFailedForSomethingElseChangesNothing)
{
  auto control = turnedOn();

  for (const auto result : { ScenePreviewResult::ended, ScenePreviewResult::failed })
  {
    const auto outcome = control.handle(answerFor(result, 0.0f, "Weather"));

    EXPECT_FALSE(outcome.request);
    EXPECT_EQ(outcome.overlay, Overlay::keep);
  }
  EXPECT_TRUE(control.active());
  EXPECT_FALSE(control.failed());
}

TEST(ScenePreviewControl, StaysOnWhileEverythingAllowsIt)
{
  auto control = turnedOn();

  const auto outcome = control.update(goodFacts());

  EXPECT_FALSE(outcome.request);
  EXPECT_EQ(outcome.overlay, Overlay::keep);
  EXPECT_TRUE(control.active());
}

TEST(ScenePreviewControl, TurnsOffWhenTheSceneOrScriptNoLongerAllowsIt)
{
  auto running = goodFacts();
  running.stopped = false;
  auto switched = goodFacts();
  switched.currentScene = newUuid();
  auto noScene = goodFacts();
  noScene.currentScene = std::nullopt;
  auto gone = goodFacts();
  gone.previewable = false;

  for (const auto& facts : { running, switched, noScene, gone })
  {
    auto control = turnedOn();

    const auto outcome = control.update(facts);

    expectOff(outcome);
    EXPECT_EQ(outcome.overlay, Overlay::clear);
    EXPECT_FALSE(control.active());
  }
}

TEST(ScenePreviewControl, ALostOrReadOnlyConnectionTurnsItOffWithNothingToSend)
{
  auto control = turnedOn();
  auto facts = goodFacts();
  facts.editable = false;

  const auto outcome = control.update(facts);

  EXPECT_FALSE(outcome.request);
  EXPECT_EQ(outcome.overlay, Overlay::clear);
  EXPECT_FALSE(control.active());
}

TEST(ScenePreviewControl, ResettingForgetsItWithoutARequest)
{
  auto control = turnedOn();

  control.reset();

  EXPECT_FALSE(control.active());
}

TEST(ScenePreviewControl, OnlyACompiledClassWithAPreviewHasOne)
{
  AssetRegistry registry;
  syncScriptClassAssets(registry, std::vector<ScriptClassInfo>{
    { .name = "DayNightCycle", .sceneScript = true, .hasPreview = true },
    { .name = "Rules", .sceneScript = true, .hasPreview = false }
  });

  EXPECT_TRUE(hasScenePreview(registry, "DayNightCycle"));
  EXPECT_FALSE(hasScenePreview(registry, "Rules"));
  EXPECT_FALSE(hasScenePreview(registry, "Missing"));
}
