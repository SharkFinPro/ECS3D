#include <gtest/gtest.h>

#include <ParticlePreviewControls.h>

#include <cmath>
#include <limits>

namespace {
  uuids::uuid makeUuid(const char* text)
  {
    return uuids::uuid::from_string(text).value();
  }

  const uuids::uuid emitterA = makeUuid("11111111-1111-4111-8111-111111111111");
  const uuids::uuid emitterB = makeUuid("22222222-2222-4222-8222-222222222222");
}

TEST(ParticlePreviewControlsTest, NoTargetGivesTheDefaultOverride)
{
  ParticlePreviewControls controls;
  controls.togglePaused();
  controls.setSpeed(2.0f);
  controls.requestRestart();

  const auto override = controls.takeOverride();

  EXPECT_FALSE(override.paused);
  EXPECT_FLOAT_EQ(override.speed, 1.0f);
  EXPECT_FALSE(override.restartRequested);
}

TEST(ParticlePreviewControlsTest, PauseShowsInTheOverride)
{
  ParticlePreviewControls controls;
  controls.retarget(emitterA);

  EXPECT_FALSE(controls.takeOverride().paused);

  controls.togglePaused();
  EXPECT_TRUE(controls.paused());
  EXPECT_TRUE(controls.takeOverride().paused);

  controls.togglePaused();
  EXPECT_FALSE(controls.takeOverride().paused);
}

TEST(ParticlePreviewControlsTest, SpeedClampsAndIgnoresNonFiniteValues)
{
  ParticlePreviewControls controls;
  controls.retarget(emitterA);

  controls.setSpeed(2.5f);
  EXPECT_FLOAT_EQ(controls.speed(), 2.5f);
  EXPECT_FLOAT_EQ(controls.takeOverride().speed, 2.5f);

  controls.setSpeed(100.0f);
  EXPECT_FLOAT_EQ(controls.speed(), ParticlePreviewControls::maxSpeed);

  controls.setSpeed(-3.0f);
  EXPECT_FLOAT_EQ(controls.speed(), ParticlePreviewControls::minSpeed);

  controls.setSpeed(2.0f);
  controls.setSpeed(std::numeric_limits<float>::quiet_NaN());
  controls.setSpeed(std::numeric_limits<float>::infinity());
  EXPECT_FLOAT_EQ(controls.speed(), 2.0f);
}

TEST(ParticlePreviewControlsTest, ARestartIsReportedOnce)
{
  ParticlePreviewControls controls;
  controls.retarget(emitterA);

  EXPECT_FALSE(controls.takeOverride().restartRequested);

  controls.requestRestart();
  EXPECT_TRUE(controls.takeOverride().restartRequested);
  EXPECT_FALSE(controls.takeOverride().restartRequested);
}

TEST(ParticlePreviewControlsTest, RetargetingToADifferentEmitterResets)
{
  ParticlePreviewControls controls;
  controls.retarget(emitterA);
  controls.togglePaused();
  controls.setSpeed(3.0f);
  controls.requestRestart();

  controls.retarget(emitterB);

  EXPECT_EQ(controls.target(), emitterB);
  const auto override = controls.takeOverride();
  EXPECT_FALSE(override.paused);
  EXPECT_FLOAT_EQ(override.speed, 1.0f);
  EXPECT_FALSE(override.restartRequested);
}

TEST(ParticlePreviewControlsTest, RetargetingToTheSameEmitterKeepsTheState)
{
  ParticlePreviewControls controls;
  controls.retarget(emitterA);
  controls.togglePaused();
  controls.setSpeed(3.0f);
  controls.requestRestart();

  controls.retarget(emitterA);

  const auto override = controls.takeOverride();
  EXPECT_TRUE(override.paused);
  EXPECT_FLOAT_EQ(override.speed, 3.0f);
  EXPECT_TRUE(override.restartRequested);
}

TEST(ParticlePreviewControlsTest, RetargetingToNothingResets)
{
  ParticlePreviewControls controls;
  controls.retarget(emitterA);
  controls.togglePaused();
  controls.setSpeed(3.0f);

  controls.retarget(std::nullopt);
  EXPECT_FALSE(controls.target().has_value());

  controls.retarget(emitterA);
  EXPECT_FALSE(controls.paused());
  EXPECT_FLOAT_EQ(controls.speed(), 1.0f);
}

TEST(ParticlePreviewControlsTest, ResetClearsTheStateAndKeepsTheTarget)
{
  ParticlePreviewControls controls;
  controls.retarget(emitterA);
  controls.togglePaused();
  controls.setSpeed(3.0f);
  controls.requestRestart();

  controls.reset();

  EXPECT_EQ(controls.target(), emitterA);
  const auto override = controls.takeOverride();
  EXPECT_FALSE(override.paused);
  EXPECT_FLOAT_EQ(override.speed, 1.0f);
  EXPECT_FALSE(override.restartRequested);
}

TEST(ParticlePreviewControlsTest, AnEffectAssetWinsOverAnEmitter)
{
  EXPECT_EQ(particlePanelEffect(emitterA, true, emitterB), emitterA);
}

TEST(ParticlePreviewControlsTest, ANonEffectAssetFallsThroughToTheEmitter)
{
  EXPECT_EQ(particlePanelEffect(emitterA, false, emitterB), emitterB);
  EXPECT_EQ(particlePanelEffect(std::nullopt, false, emitterB), emitterB);
}

TEST(ParticlePreviewControlsTest, ANilEmitterEffectGivesNothing)
{
  EXPECT_FALSE(particlePanelEffect(std::nullopt, false, uuids::uuid{}).has_value());
  EXPECT_FALSE(particlePanelEffect(emitterA, false, uuids::uuid{}).has_value());
}

TEST(ParticlePreviewControlsTest, NothingSelectedGivesNothing)
{
  EXPECT_FALSE(particlePanelEffect(std::nullopt, false, std::nullopt).has_value());
}

TEST(ParticlePreviewControlsTest, ReadoutFormatsElapsedTimeAndAliveCount)
{
  EXPECT_EQ(particlePreviewReadout(1.25f, 340), "1.25 s, 340 alive");
  EXPECT_EQ(particlePreviewReadout(0.0f, 0), "0.00 s, 0 alive");
}
