#include <gtest/gtest.h>

#include "TerrainBrushSession.h"

#include "TerrainBrushSessionTestHelpers.h"
#include <terrain/TerrainBrush.h>
#include <terrain/TerrainEdit.h>
#include <terrain/TerrainRaycast.h>
#include <terrain/TerrainVolume.h>
#include <Protocol.h>

#include <chrono>
#include <cstddef>
#include <optional>
#include <stdexcept>
#include <vector>

using namespace brushSessionTest;

TEST(TerrainBrushSessionTest, EndingForAReplacedVolumeSendsTheRedistanceButLeavesTheOldVolumeAlone)
{
  Env env;
  Env control;
  Recorder replaced;
  Recorder normal;
  TerrainBrushSession session;
  TerrainBrushSession controlSession;

  drag(session, env, templateOp(terrain::BrushOp::Kind::add), replaced);
  drag(controlSession, control, templateOp(terrain::BrushOp::Kind::add), normal);
  const terrain::TerrainVolume::ChunkMap beforeEnd = env.volume->snapshotChunks();
  const terrain::TerrainVolume::ChunkMap controlBeforeEnd = control.volume->snapshotChunks();

  const Env other;
  ASSERT_TRUE(session.endFor(other.volume, true, replaced.sender()).has_value());
  ASSERT_TRUE(controlSession.endFor(control.volume, true, normal.sender()).has_value());

  EXPECT_FALSE(session.active());

  terrain::TerrainVolume untouchedCopy(voxel);
  untouchedCopy.restoreChunks(beforeEnd);
  EXPECT_TRUE(sameChunks(*env.volume, untouchedCopy));

  terrain::TerrainVolume controlCopy(voxel);
  controlCopy.restoreChunks(controlBeforeEnd);
  EXPECT_FALSE(sameChunks(*control.volume, controlCopy));

  const std::vector<terrain::TerrainEditPayload> replacedPayloads = replaced.payloads();
  const std::vector<terrain::TerrainEditPayload> normalPayloads = normal.payloads();
  ASSERT_EQ(replacedPayloads.size(), normalPayloads.size());
  ASSERT_GT(replacedPayloads.size(), 0u);
  EXPECT_EQ(replacedPayloads.back().kind, terrain::TerrainEditKind::redistance);

  // No request for the final state of a volume nobody holds any more; the same-volume end asks for it.
  EXPECT_EQ(replaced.sent.size(), replacedPayloads.size());
  EXPECT_GT(normal.sent.size(), normalPayloads.size());
}

TEST(TerrainBrushSessionTest, EndingWithoutEditingDropsTheStrokeAndSendsNothing)
{
  Env env;
  Recorder recorder;
  TerrainBrushSession session;

  drag(session, env, templateOp(terrain::BrushOp::Kind::add), recorder);
  const size_t sentWhileDragging = recorder.sent.size();

  EXPECT_FALSE(session.endFor(env.volume, false, recorder.sender()).has_value());
  EXPECT_FALSE(session.active());
  EXPECT_EQ(recorder.sent.size(), sentWhileDragging);

  // The editable path of the same stroke sends its redistance.
  Env other;
  Recorder editable;
  TerrainBrushSession again;
  drag(again, other, templateOp(terrain::BrushOp::Kind::add), editable);
  const size_t before = editable.sent.size();
  EXPECT_TRUE(again.endFor(other.volume, true, editable.sender()).has_value());
  EXPECT_GT(editable.sent.size(), before);
}

TEST(TerrainBrushAdvanceTest, ThePressReadsTheTemplateOnceAndTheDragPaintsWithIt)
{
  Frames frames;

  EXPECT_TRUE(frames.frame(pressedAt(false), hitAt({ 40.0f, 10.0f, 40.0f })).changed);
  EXPECT_TRUE(frames.frame(pressedAt(true), hitAt({ 60.0f, 10.0f, 40.0f })).changed);
  EXPECT_TRUE(frames.frame(pressedAt(true), hitAt({ 70.0f, 10.0f, 40.0f })).changed);

  EXPECT_EQ(frames.templateCalls, 1);
  EXPECT_GT(frames.brushCount(), 3u);

  // Not pressed: nothing begins, so the template is not read.
  Frames idle;
  const TerrainPointer hover = makeTerrainPointer(false, false, true, false, false, true);
  EXPECT_FALSE(idle.frame(hover, hitAt({ 40.0f, 10.0f, 40.0f })).changed);
  EXPECT_EQ(idle.templateCalls, 0);
}

TEST(TerrainBrushAdvanceTest, ReleaseEndsTheStrokeAndSendsTheRedistance)
{
  Frames frames;
  frames.frame(pressedAt(false), hitAt({ 40.0f, 10.0f, 40.0f }));
  frames.frame(pressedAt(true), hitAt({ 60.0f, 10.0f, 40.0f }));
  const size_t brushes = frames.recorder.sent.size();

  const auto released = frames.frame(makeTerrainPointer(false, true, true, false, false, true),
                                     hitAt({ 60.0f, 10.0f, 40.0f }));

  EXPECT_TRUE(released.ended);
  EXPECT_FALSE(frames.session.active());
  EXPECT_GT(frames.recorder.sent.size(), brushes);
}

TEST(TerrainBrushAdvanceTest, ALostHitDoesNotBridgeTheGapWhenThePointerComesBack)
{
  Frames gap;
  gap.frame(pressedAt(false), hitAt({ 40.0f, 10.0f, 40.0f }));
  gap.frame(pressedAt(true), std::nullopt);
  const size_t beforeReturn = gap.brushCount();
  gap.frame(pressedAt(true), hitAt({ 120.0f, 10.0f, 40.0f }));

  EXPECT_EQ(gap.brushCount() - beforeReturn, 1u);

  Frames bridged;
  bridged.frame(pressedAt(false), hitAt({ 40.0f, 10.0f, 40.0f }));
  const size_t beforeJump = bridged.brushCount();
  bridged.frame(pressedAt(true), hitAt({ 120.0f, 10.0f, 40.0f }));

  EXPECT_GT(bridged.brushCount() - beforeJump, 3u);
}

TEST(TerrainBrushAdvanceTest, FlyingPaintsNothingBreaksThePathAndReleaseStillEnds)
{
  Frames frames;
  frames.frame(pressedAt(false), hitAt({ 40.0f, 10.0f, 40.0f }));
  const size_t afterPress = frames.brushCount();

  const auto whileFlying = frames.frame(pressedAt(true, true), hitAt({ 120.0f, 10.0f, 40.0f }));
  EXPECT_FALSE(whileFlying.changed);
  EXPECT_FALSE(whileFlying.ended);
  EXPECT_TRUE(frames.session.active());
  EXPECT_EQ(frames.brushCount(), afterPress);

  frames.frame(pressedAt(true), hitAt({ 140.0f, 10.0f, 40.0f }));
  EXPECT_EQ(frames.brushCount(), afterPress + 1);

  EXPECT_TRUE(frames.frame(makeTerrainPointer(false, true, true, false, true, true), std::nullopt).ended);
}

TEST(TerrainBrushAdvanceTest, AReplacedVolumeEndsTheStrokeWithItsRedistance)
{
  Frames frames;
  frames.frame(pressedAt(false), hitAt({ 40.0f, 10.0f, 40.0f }));
  frames.frame(pressedAt(true), hitAt({ 60.0f, 10.0f, 40.0f }));
  const size_t sentBefore = frames.recorder.sent.size();

  Env replacement;
  const auto result = frames.session.advance(terrainId, replacement.volume, emptyHash, true, pressedAt(true),
                                            hitAt({ 60.0f, 10.0f, 40.0f }), [] { return terrain::BrushOp{}; },
                                            frames.recorder.sender());

  EXPECT_TRUE(result.ended);
  EXPECT_FALSE(frames.session.active());
  ASSERT_GT(frames.recorder.sent.size(), sentBefore);
  EXPECT_EQ(frames.recorder.payloads().back().kind, terrain::TerrainEditKind::redistance);
}

TEST(TerrainBrushAdvanceTest, WithoutEditingNoStrokeBeginsAndNothingIsPredictedOrSent)
{
  Frames frames;
  frames.editable = false;

  const auto refused = frames.frame(pressedAt(false), hitAt({ 40.0f, 10.0f, 40.0f }));

  EXPECT_FALSE(refused.changed);
  EXPECT_FALSE(frames.session.active());
  EXPECT_EQ(frames.templateCalls, 0);
  EXPECT_TRUE(frames.recorder.sent.empty());

  const Env untouched;
  EXPECT_TRUE(sameChunks(*frames.env.volume, *untouched.volume));

  // The control: the same press with editing allowed begins and sends.
  Frames editable;
  EXPECT_TRUE(editable.frame(pressedAt(false), hitAt({ 40.0f, 10.0f, 40.0f })).changed);
  EXPECT_TRUE(editable.session.active());
  EXPECT_FALSE(editable.recorder.sent.empty());
}

TEST(TerrainBrushSessionTest, ASendThatThrowsAtReleaseLeavesTheSessionIdleAndLosesTheRest)
{
  Env env;
  Recorder recorder;
  TerrainBrushSession session;
  drag(session, env, templateOp(terrain::BrushOp::Kind::add), recorder);

  size_t calls = 0;
  const TerrainBrushSession::Send failing = [&calls](const net::Message&) {
    ++calls;
    throw std::runtime_error("connection lost");
  };

  EXPECT_THROW(static_cast<void>(session.end(failing)), std::runtime_error);
  EXPECT_EQ(calls, 1u);
  EXPECT_FALSE(session.active());
  EXPECT_EQ(session.volume(), nullptr);
  EXPECT_TRUE(session.touched().empty());

  // The control: a session that ended normally sent more than that first message.
  Env other;
  Recorder normal;
  TerrainBrushSession again;
  drag(again, other, templateOp(terrain::BrushOp::Kind::add), normal);
  const size_t beforeEnd = normal.sent.size();
  static_cast<void>(again.end(normal.sender()));
  EXPECT_GT(normal.sent.size() - beforeEnd, 1u);

  // The failed session takes a new stroke.
  EXPECT_TRUE(session.begin(terrainId, env.volume, emptyHash, templateOp(terrain::BrushOp::Kind::add),
                            hitAt({ 40.0f, 10.0f, 40.0f }), recorder.sender()));
}

TEST(TerrainBrushSessionFlowTest, AHeldPointerAppliesAgainAndRefreshesItsSurface)
{
  Env env;
  Recorder recorder;
  TerrainBrushSession session;
  const auto makeTemplate = [] { return templateOp(terrain::BrushOp::Kind::add); };
  const auto hit = hitAt({ 40.0f, 10.0f, 40.0f });
  auto now = std::chrono::steady_clock::time_point{} + std::chrono::hours(1);

  session.advance(terrainId, env.volume, emptyHash, true, pressedAt(false), hit, makeTemplate, recorder.sender(), now);
  ASSERT_TRUE(session.active());
  const auto surfaceAtPress = session.strokeSurface();
  const size_t afterPress = recorder.payloads().size();

  // Held still for less than the interval: nothing more.
  now += TerrainBrushSession::holdInterval / 2;
  session.advance(terrainId, env.volume, emptyHash, true, pressedAt(true), hit, makeTemplate, recorder.sender(), now);
  EXPECT_EQ(recorder.payloads().size(), afterPress);

  // Held past the interval: one more application at the same place.
  now += TerrainBrushSession::holdInterval;
  session.advance(terrainId, env.volume, emptyHash, true, pressedAt(true), hit, makeTemplate, recorder.sender(), now);
  EXPECT_EQ(recorder.payloads().size(), afterPress + 1);
  EXPECT_EQ(session.strokeSurface(), surfaceAtPress);

  // Held past the surface refresh: the cursor now aims at the grown terrain.
  now += TerrainBrushSession::surfaceRefresh;
  session.advance(terrainId, env.volume, emptyHash, true, pressedAt(true), hit, makeTemplate, recorder.sender(), now);
  EXPECT_NE(session.strokeSurface(), surfaceAtPress);

  // Without a clock a still pointer applies nothing.
  const size_t beforeUntimed = recorder.payloads().size();
  session.advance(terrainId, env.volume, emptyHash, true, pressedAt(true), hit, makeTemplate, recorder.sender());
  EXPECT_EQ(recorder.payloads().size(), beforeUntimed);
}

TEST(TerrainBrushSessionFlowTest, ASubtractStrokeAimsAtTheLiveTerrain)
{
  Env env;
  Recorder recorder;
  TerrainBrushSession session;

  ASSERT_TRUE(session.begin(terrainId, env.volume, emptyHash, templateOp(terrain::BrushOp::Kind::subtract),
                            hitAt({ 40.0f, 10.0f, 40.0f }), recorder.sender()));
  EXPECT_EQ(session.strokeSurface(), nullptr);
  static_cast<void>(session.end(recorder.sender()));

  ASSERT_TRUE(session.begin(terrainId, env.volume, emptyHash, templateOp(terrain::BrushOp::Kind::add),
                            hitAt({ 40.0f, 10.0f, 40.0f }), recorder.sender()));
  EXPECT_NE(session.strokeSurface(), nullptr);
}

TEST(TerrainBrushSessionFlowTest, ASubtractJumpStartsANewSegmentInsteadOfCuttingATrench)
{
  Env env;
  Recorder recorder;
  TerrainBrushSession session;
  const auto makeTemplate = [] { return templateOp(terrain::BrushOp::Kind::subtract, 4.0f); };

  session.advance(terrainId, env.volume, emptyHash, true, pressedAt(false), hitAt({ 40.0f, 2.0f, 40.0f }), makeTemplate,
                  recorder.sender());
  ASSERT_TRUE(session.active());
  const size_t afterPress = recorder.payloads().size();

  // From the bottom of a hole up to the surface far beyond a brush radius: one application at the hit, none between.
  session.advance(terrainId, env.volume, emptyHash, true, pressedAt(true), hitAt({ 60.0f, 10.0f, 40.0f }), makeTemplate,
                  recorder.sender());
  ASSERT_EQ(recorder.payloads().size(), afterPress + 1);
  EXPECT_FLOAT_EQ(recorder.payloads().back().brush.center.x, 60.0f);

  // A fast drag across level ground is no rise out of a hole: it still bridges with spaced applications.
  const size_t beforeDrag = recorder.payloads().size();
  session.advance(terrainId, env.volume, emptyHash, true, pressedAt(true), hitAt({ 80.0f, 10.0f, 40.0f }), makeTemplate,
                  recorder.sender());
  EXPECT_GT(recorder.payloads().size(), beforeDrag + 1);
}

TEST(TerrainBrushSessionFlowTest, EveryBrushOfAStrokeCarriesTheHashTakenAtThePress)
{
  constexpr uint64_t pressHash = 0x8123456789ABCDEFull;
  constexpr uint64_t laterHash = 0x0FEDCBA987654321ull;
  constexpr uint64_t nextStrokeHash = 0xC0FFEE0000000001ull;

  Env env;
  Recorder recorder;
  TerrainBrushSession session;
  const auto makeTemplate = [] { return templateOp(terrain::BrushOp::Kind::paint); };

  session.advance(terrainId, env.volume, pressHash, true, pressedAt(false), hitAt({ 40.0f, 10.0f, 40.0f }),
                  makeTemplate, recorder.sender());
  session.advance(terrainId, env.volume, laterHash, true, pressedAt(true), hitAt({ 60.0f, 10.0f, 40.0f }),
                  makeTemplate, recorder.sender());
  session.advance(terrainId, env.volume, laterHash, true, pressedAt(true), hitAt({ 60.0f, 10.0f, 70.0f }),
                  makeTemplate, recorder.sender());
  session.advance(terrainId, env.volume, laterHash, true, makeTerrainPointer(false, true, true, false, false, true),
                  hitAt({ 60.0f, 10.0f, 70.0f }), makeTemplate, recorder.sender());
  ASSERT_FALSE(session.active());

  size_t brushes = 0;

  for (const auto& payload : recorder.payloads())
  {
    if (payload.kind == terrain::TerrainEditKind::brush)
    {
      EXPECT_EQ(payload.paletteHash, pressHash);
      ++brushes;
    }
  }

  EXPECT_GT(brushes, 2u);

  Recorder second;
  ASSERT_TRUE(session.begin(terrainId, env.volume, nextStrokeHash, templateOp(terrain::BrushOp::Kind::paint),
                            hitAt({ 40.0f, 10.0f, 40.0f }), second.sender()));
  const auto firstOfSecond = second.payloads();
  ASSERT_FALSE(firstOfSecond.empty());
  EXPECT_EQ(firstOfSecond.front().paletteHash, nextStrokeHash);
}
