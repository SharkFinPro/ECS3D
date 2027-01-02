#include <gtest/gtest.h>

#include <AnimationPose.h>
#include <assets/AssetRegistry.h>
#include <objects/components/Animator.h>

#include <Protocol.h>
#include <nlohmann/json.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include <uuid.h>

namespace {
  const uuids::uuid model = uuids::uuid::from_string("01234567-89ab-4def-8123-456789abcdef").value();
  constexpr float tickSeconds = 0.1f;

  // A quarter turn about z, so that a child's x is the model's y.
  const glm::quat quarterTurn = glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 0.0f, 1.0f));

  Skeleton skeletonFrom(std::vector<Bone> bones)
  {
    return Skeleton::create(std::move(bones)).value();
  }

  Skeleton testSkeleton()
  {
    return skeletonFrom({
      { "hips", -1, { .rotation = quarterTurn, .translation = { 1.0f, 0.0f, 0.0f } } },
      { "spine", 0, { .translation = { 2.0f, 0.0f, 0.0f } } },
      { "arm", 0, { .translation = { 0.0f, 3.0f, 0.0f } } }
    });
  }

  vke::RigBone rigBone(const std::string& name, const int32_t parent, const glm::vec3& translation,
                       const glm::quat& rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f))
  {
    return { .name = name, .parent = parent, .rest = { .rotation = rotation, .translation = translation } };
  }

  std::vector<vke::RigBone> modelBones()
  {
    return { rigBone("hips", -1, { 1.0f, 0.0f, 0.0f }, quarterTurn), rigBone("spine", 0, { 2.0f, 0.0f, 0.0f }),
             rigBone("arm", 0, { 0.0f, 3.0f, 0.0f }) };
  }

  // The spine goes from x = 2 to x = 4 over one second.
  AnimationClip walkClip(const float end = 4.0f)
  {
    return { .name = "walk", .duration = 1.0f, .sampleRate = 1.0f,
             .tracks = { { .bone = "spine", .translations = { { 2.0f, 0.0f, 0.0f }, { end, 0.0f, 0.0f } } } } };
  }

  // The spine goes from x = 6 to x = 10 over one second.
  AnimationClip runClip()
  {
    return { .name = "run", .duration = 1.0f, .sampleRate = 1.0f,
             .tracks = { { .bone = "spine", .translations = { { 6.0f, 0.0f, 0.0f }, { 10.0f, 0.0f, 0.0f } } } } };
  }

  // The spine ends up past what a float holds.
  AnimationClip hugeClip()
  {
    return { .name = "huge", .duration = 1.0f, .sampleRate = 1.0f,
             .tracks = { { .bone = "hips", .scales = { 1e30f } },
                         { .bone = "spine", .translations = { { 1e30f, 0.0f, 0.0f } } } } };
  }

  struct Stage {
    AssetRegistry registry;
    ClipBindings bindings;
    Animator server;
    Animator view;
    std::vector<vke::RigBone> bones = modelBones();
    RigSkeleton rig;
    RigPlayback playback;
    uuids::uuid walk;
    uuids::uuid run;
    uuids::uuid huge;

    Stage()
    {
      const auto skeletonRecord = makeSkeletonRecord(model, testSkeleton());
      registry.registerAsset(skeletonRecord);
      walk = add(walkClip());
      run = add(runClip());
      huge = add(hugeClip());
      rig = matchRigSkeleton(registry.skeleton(skeletonRecord.uuid), bones);
    }

    uuids::uuid add(const AnimationClip& clip)
    {
      const auto record = makeClipRecord(model, clip);
      registry.registerAsset(record);

      return record.uuid;
    }

    void useModel(std::vector<vke::RigBone> other)
    {
      bones = std::move(other);
      rig = matchRigSkeleton(rig.asset, bones);
    }

    // Replicates the server's component to the view's, as the wire does.
    void deliver()
    {
      net::Message message(net::MessageType::undefined);
      server.pack(message);
      server.markStateSent();
      net::MessageReader reader(message);
      static_cast<void>(reader.read<ComponentType>());
      view.unpack(reader);
    }

    void play(const uuids::uuid& clip, const std::uint64_t tick, const float phase = 0.0f)
    {
      server.play(clip, 0.0f, phase, tick);
      deliver();
    }

    void fadeTo(const uuids::uuid& clip, const float blend, const std::uint64_t tick, const float phase = 0.0f)
    {
      server.play(clip, blend, phase, tick);
      deliver();
    }

    void setPhase(const float phase, const float seconds, const std::uint64_t tick)
    {
      server.setPhase(phase, seconds, tick);
      deliver();
    }

    void setSpeed(const float speed, const std::uint64_t tick)
    {
      server.setSpeed(speed, tick, tickSeconds, 1.0f);
      deliver();
    }

    [[nodiscard]] float spineX() const
    {
      return position("spine").y;
    }

    void update(const AnimationFrame& frame)
    {
      playback.update(frame, &view, registry, bindings, rig, bones);
    }

    void at(const double tick)
    {
      update({ .stopped = false, .shown = ShownTick{ tick, tickSeconds } });
    }

    void paused()
    {
      update({ .stopped = false, .shown = std::nullopt });
    }

    [[nodiscard]] glm::vec3 position(const std::string& name) const
    {
      for (std::size_t i = 0; i < bones.size(); ++i)
      {
        if (bones[i].name == name)
        {
          return playback.pose()[i].translation;
        }
      }

      return glm::vec3(-1000.0f);
    }
  };

  void expectNear(const glm::vec3& actual, const glm::vec3& expected)
  {
    EXPECT_NEAR(actual.x, expected.x, 1e-4f);
    EXPECT_NEAR(actual.y, expected.y, 1e-4f);
    EXPECT_NEAR(actual.z, expected.z, 1e-4f);
  }

  // The spine in model space when its local x is this.
  void expectSpine(const Stage& stage, const float x)
  {
    SCOPED_TRACE(x);
    expectNear(stage.position("spine"), { 1.0f, x, 0.0f });
  }
}

TEST(AnimationPose, ALoopingClipIsResolvedMidWayAndPastItsWrap)
{
  Stage stage;
  stage.play(stage.walk, 0);

  stage.at(5.0);
  ASSERT_EQ(stage.playback.pose().size(), 3u);
  expectNear(stage.position("hips"), { 1.0f, 0.0f, 0.0f });
  expectSpine(stage, 3.0f);
  expectNear(stage.position("arm"), { -2.0f, 0.0f, 0.0f });
  for (const auto& bone : stage.playback.pose())
  {
    EXPECT_NEAR(std::abs(glm::dot(bone.rotation, quarterTurn)), 1.0f, 1e-4f);
    EXPECT_NEAR(bone.scale, 1.0f, 1e-4f);
  }

  stage.at(13.0);
  expectSpine(stage, 2.6f);
}

TEST(AnimationPose, AClipThatDoesNotLoopHoldsItsEnd)
{
  Stage stage;
  stage.server.setClip(stage.walk);
  stage.server.setLoop(false);
  stage.server.resetForStart(0);
  stage.deliver();

  stage.at(100.0);
  expectSpine(stage, 4.0f);
  stage.at(200.0);
  expectSpine(stage, 4.0f);
}

TEST(AnimationPose, ANegativeSpeedPlaysBackward)
{
  Stage stage;
  stage.server.setClip(stage.walk);
  stage.server.setSpeed(-1.0f);
  stage.server.resetForStart(0);
  stage.deliver();

  stage.at(3.0);
  expectSpine(stage, 3.4f);
}

TEST(AnimationPose, ANilOrUnknownClipIsTheRestPose)
{
  Stage stage;
  for (const auto& clip : { uuids::uuid{}, model })
  {
    stage.play(stage.walk, 0);
    stage.at(5.0);
    expectSpine(stage, 3.0f);

    stage.play(clip, 5);
    stage.at(7.0);
    expectSpine(stage, 2.0f);
    expectNear(stage.position("arm"), { -2.0f, 0.0f, 0.0f });
  }
}

TEST(AnimationPose, AStoppedSceneOrNoAnimatorIsAtRestAndDropsWhatArrived)
{
  Stage stage;
  stage.play(stage.walk, 0);
  stage.at(5.0);
  expectSpine(stage, 3.0f);

  stage.play(stage.walk, 6, 0.5f);
  stage.update({ .stopped = true, .shown = ShownTick{ 8.0, tickSeconds } });
  expectSpine(stage, 2.0f);
  EXPECT_TRUE(stage.view.takeArrivedStates().empty());

  stage.at(8.0);
  expectSpine(stage, 3.4f);

  stage.playback.update({ .stopped = false }, nullptr, stage.registry, stage.bindings, stage.rig, stage.bones);
  expectSpine(stage, 2.0f);
}

TEST(AnimationPose, WhilePausedThePoseHoldsAndThenGoesOn)
{
  Stage stage;
  stage.play(stage.walk, 0);
  stage.at(3.0);
  expectSpine(stage, 2.6f);

  stage.paused();
  expectSpine(stage, 2.6f);
  // A new state waits too, until a tick is drawn again.
  stage.play(uuids::uuid{}, 3);
  stage.paused();
  expectSpine(stage, 2.6f);

  stage.at(4.0);
  expectSpine(stage, 2.0f);
}

TEST(AnimationPose, AfterAPauseTheClipGoesOnFromWhereItWas)
{
  // Long before the pause at 100, and so late that its moved start is still ahead of the first tick drawn.
  for (const std::uint64_t start : { std::uint64_t{91}, std::uint64_t{97} })
  {
    SCOPED_TRACE(start);
    Stage stage;
    static_cast<void>(stage.server.startIfNeeded(0));
    stage.play(stage.walk, start);
    stage.at(static_cast<double>(start));
    stage.at(98.0);
    const float held = 2.0f + 0.2f * static_cast<float>(98 - start);
    expectSpine(stage, held);
    stage.paused();

    static_cast<void>(stage.server.resume(100, 1000));
    stage.deliver();
    // Still on the ticks from before the pause.
    stage.at(98.0);
    expectSpine(stage, held);

    stage.at(994.0);
    expectSpine(stage, start == 91 ? 2.6f : 2.0f);
    stage.at(998.0);
    expectSpine(stage, held);
  }
}

TEST(AnimationPose, BeforeAnyTickTheStateShowsAtItsStart)
{
  Stage stage;
  stage.play(stage.walk, 100, 0.5f);

  stage.paused();
  expectSpine(stage, 3.0f);
}

TEST(AnimationPose, AStateAheadIsNotShownUntilItsTick)
{
  Stage stage;
  stage.play(uuids::uuid{}, 0);
  stage.at(1.0);

  stage.play(stage.walk, 20, 0.5f);
  stage.at(19.0);
  expectSpine(stage, 2.0f);
  stage.at(20.0);
  expectSpine(stage, 3.0f);
}

TEST(AnimationPose, TwoStatesThatArrivedInOneFrameApplyInOrder)
{
  Stage stage;
  stage.play(uuids::uuid{}, 0);
  stage.at(1.0);

  stage.play(stage.walk, 10);
  stage.play(uuids::uuid{}, 20);

  stage.at(15.0);
  expectSpine(stage, 3.0f);
  stage.at(21.0);
  expectSpine(stage, 2.0f);
}

TEST(AnimationPose, ANewPlaybackUsesTheNewestStateAlone)
{
  Stage stage;
  stage.play(stage.walk, 10, 0.5f);
  stage.play(uuids::uuid{}, 20);

  stage.at(15.0);
  expectSpine(stage, 2.0f);
}

TEST(AnimationPose, ASwappedModelKeepsTheStateAndEveryBonesPose)
{
  Stage stage;
  stage.play(stage.walk, 0);
  stage.at(5.0);
  const auto spine = stage.position("spine");
  const auto arm = stage.position("arm");

  stage.useModel({ rigBone("hips", -1, { 1.0f, 0.0f, 0.0f }, quarterTurn), rigBone("arm", 0, { 0.0f, 3.0f, 0.0f }),
                   rigBone("spine", 0, { 2.0f, 0.0f, 0.0f }) });
  stage.at(5.0);

  expectNear(stage.position("spine"), spine);
  expectNear(stage.position("arm"), arm);
}

TEST(AnimationPose, ABoneTheSkeletonLacksKeepsItsRestOnItsParent)
{
  Stage stage;
  auto bones = modelBones();
  bones.push_back(rigBone("tail", 1, { 1.0f, 0.0f, 0.0f }));
  stage.useModel(bones);
  stage.play(stage.walk, 0);

  stage.at(5.0);
  expectSpine(stage, 3.0f);
  expectNear(stage.position("tail"), { 1.0f, 4.0f, 0.0f });

  // Another model on the same skeleton and phase, different only in this bone.
  bones.back().rest.translation = { 2.0f, 0.0f, 0.0f };
  stage.useModel(bones);
  stage.at(5.0);
  expectNear(stage.position("tail"), { 1.0f, 5.0f, 0.0f });
}

TEST(AnimationPose, ANonFinitePoseIsNotTaken)
{
  Stage stage;
  stage.play(stage.walk, 0);
  stage.at(5.0);

  stage.play(stage.huge, 5);
  stage.at(6.0);
  expectSpine(stage, 3.0f);

  stage.play(stage.walk, 6);
  stage.at(9.0);
  expectSpine(stage, 2.6f);
}

TEST(AnimationPose, ANonFinitePoseWithNoPreviousOneIsTheModelsRest)
{
  Stage stage;
  stage.play(stage.huge, 0);
  stage.at(1.0);
  ASSERT_EQ(stage.playback.pose().size(), 3u);
  expectSpine(stage, 2.0f);

  // The previous pose is another model's, in another bone order.
  stage.useModel({ rigBone("hips", -1, { 1.0f, 0.0f, 0.0f }, quarterTurn), rigBone("arm", 0, { 0.0f, 3.0f, 0.0f }),
                   rigBone("spine", 0, { 2.0f, 0.0f, 0.0f }) });
  stage.at(1.0);
  expectSpine(stage, 2.0f);
  expectNear(stage.position("arm"), { -2.0f, 0.0f, 0.0f });
}

TEST(AnimationPose, TwoPlaybacksOfOneStateAndTickGiveOnePose)
{
  Stage stage;
  stage.play(stage.walk, 0);
  stage.at(3.7);

  Animator other;
  net::Message message(net::MessageType::undefined);
  stage.server.pack(message);
  net::MessageReader reader(message);
  static_cast<void>(reader.read<ComponentType>());
  other.unpack(reader);

  RigPlayback second;
  second.update({ .stopped = false, .shown = ShownTick{ 3.7, tickSeconds } }, &other, stage.registry, stage.bindings,
                stage.rig, stage.bones);

  ASSERT_EQ(second.pose().size(), stage.playback.pose().size());
  for (std::size_t i = 0; i < second.pose().size(); ++i)
  {
    EXPECT_TRUE(second.pose()[i] == stage.playback.pose()[i]) << i;
  }
}

TEST(AnimationPose, AChangedClipBodyIsPickedUp)
{
  Stage stage;
  stage.play(stage.walk, 0);
  stage.at(5.0);
  expectSpine(stage, 3.0f);

  ASSERT_EQ(stage.add(walkClip(6.0f)), stage.walk);
  stage.at(5.0);
  expectSpine(stage, 4.0f);
}

TEST(AnimationPose, UpdatesWriteThePoseInPlace)
{
  Stage stage;
  stage.play(stage.walk, 0);
  stage.at(0.0);
  const auto* data = stage.playback.pose().data();
  const auto start = stage.position("spine");

  for (int i = 1; i <= 50; ++i)
  {
    stage.at(i);
    EXPECT_EQ(stage.playback.pose().data(), data) << i;

    if (i == 5)
    {
      // Half way through the clip, so the pose written there is another one.
      EXPECT_GT(glm::distance(stage.position("spine"), start), 0.5f);
    }
  }
}

TEST(AnimationPose, ABindingIsMadeOncePerClipAndSkeleton)
{
  Stage stage;
  const auto clip = stage.registry.animationClip(stage.walk);

  const auto first = stage.bindings.get(clip, stage.rig.asset);
  ASSERT_NE(first, nullptr);
  EXPECT_EQ(stage.bindings.get(clip, stage.rig.asset), first);
  EXPECT_EQ(stage.bindings.get(nullptr, stage.rig.asset), nullptr);

  stage.bindings.clear();
  EXPECT_NE(stage.bindings.get(clip, stage.rig.asset), first);
}

TEST(AnimationPose, RepeatedBoneNamesMatchAsTheImportNamedThem)
{
  const auto asset = std::make_shared<const SkeletonAsset>(SkeletonAsset{
    model, skeletonFrom({ { "arm", -1, {} }, { "arm_2", 0, {} } }) });
  const std::vector<vke::RigBone> bones = { rigBone("arm", -1, {}), rigBone("arm", 0, {}), rigBone("leg", 0, {}) };

  const auto rig = matchRigSkeleton(asset, bones);

  EXPECT_EQ(rig.boneOf, (std::vector<int32_t>{ 0, 1, -1 }));
}

TEST(AnimationPose, ANewClipFadesInOverTheOneThatPlaysOn)
{
  Stage stage;
  stage.play(stage.walk, 0);
  stage.at(5.0);
  stage.fadeTo(stage.run, 1.0f, 12);

  // Walk at x = 2 + 2 * phase, run at 6 + 4 * phase, and the weight eased.
  stage.at(12.0);
  expectSpine(stage, 2.4f);
  stage.at(14.5);
  expectSpine(stage, 2.9f + 0.15625f * (7.0f - 2.9f));
  stage.at(17.0);
  expectSpine(stage, (3.4f + 8.0f) / 2.0f);
  stage.at(23.0);
  expectSpine(stage, 6.4f);
}

TEST(AnimationPose, AChangeMidFadeStartsFromTheShownPose)
{
  Stage stage;
  stage.play(stage.walk, 0);
  stage.at(5.0);
  stage.fadeTo(stage.run, 1.0f, 12);
  stage.at(15.0);

  stage.fadeTo(stage.walk, 1.0f, 17);
  stage.at(16.999);
  EXPECT_NEAR(stage.spineX(), 5.7f, 1e-2f);
  stage.at(17.0);
  expectSpine(stage, 5.7f);
  stage.at(17.001);
  EXPECT_NEAR(stage.spineX(), 5.7f, 1e-2f);

  stage.at(22.0);
  expectSpine(stage, (5.7f + 3.0f) / 2.0f);

  stage.fadeTo(stage.run, 1.0f, 22);
  stage.at(22.0);
  expectSpine(stage, 4.35f);
  stage.at(27.0);
  expectSpine(stage, (4.35f + 8.0f) / 2.0f);
}

TEST(AnimationPose, ChangesOfSpeedLeaveTheFadeAsItWas)
{
  Stage stage;
  stage.play(stage.walk, 0);
  stage.at(5.0);
  stage.fadeTo(stage.run, 0.2f, 12);
  stage.at(12.0);

  for (std::uint64_t tick = 13; tick <= 32; ++tick)
  {
    stage.setSpeed(1.0f, tick);
    stage.at(static_cast<double>(tick));

    const float phase = static_cast<float>((tick - 12) % 10) * 0.1f;
    const float run = 6.0f + 4.0f * phase;
    EXPECT_NEAR(stage.spineX(), tick == 13 ? (2.6f + run) / 2.0f : run, 1e-3f) << tick;
  }
}

TEST(AnimationPose, APhaseGlidesTheShorterWayRound)
{
  Stage stage;
  stage.setSpeed(0.0f, 0);
  stage.play(stage.walk, 0, 0.9f);
  stage.at(5.0);
  stage.setPhase(0.1f, 1.0f, 10);

  stage.at(10.0);
  expectSpine(stage, 3.8f);
  stage.at(15.0);
  expectSpine(stage, 2.0f);
  stage.at(20.0);
  expectSpine(stage, 2.2f);
  stage.at(30.0);
  expectSpine(stage, 2.2f);
}

TEST(AnimationPose, AGlideAlsoWorksAtSpeed)
{
  Stage stage;
  stage.play(stage.walk, 0);
  stage.at(5.0);
  stage.setPhase(0.5f, 1.0f, 12);

  stage.at(12.0);
  expectSpine(stage, 2.4f);
  stage.at(17.0);
  expectSpine(stage, 3.7f);
  stage.at(22.0);
  expectSpine(stage, 3.0f);
}

TEST(AnimationPose, ANewGlideStartsFromThePhaseShown)
{
  Stage stage;
  stage.setSpeed(0.0f, 0);
  stage.play(stage.walk, 0);
  stage.at(5.0);
  stage.setPhase(0.4f, 1.0f, 10);
  stage.at(15.0);
  expectSpine(stage, 2.4f);

  stage.setPhase(0.1f, 1.0f, 15);
  stage.at(15.0);
  expectSpine(stage, 2.4f);
  stage.at(20.0);
  expectSpine(stage, 2.3f);
  stage.at(25.0);
  expectSpine(stage, 2.2f);
}

TEST(AnimationPose, AGlideDuringAFadeDoesBoth)
{
  Stage stage;
  stage.setSpeed(0.0f, 0);
  stage.play(stage.walk, 0);
  stage.at(5.0);
  stage.fadeTo(stage.run, 1.0f, 10);
  stage.setPhase(0.4f, 1.0f, 12);

  stage.at(15.0);
  expectSpine(stage, (2.0f + 6.48f) / 2.0f);
  stage.at(22.0);
  expectSpine(stage, 7.6f);
}

TEST(AnimationPose, AChangeOfSpeedKeepsTheGlideAndZeroSecondsCut)
{
  Stage stage;
  stage.setSpeed(0.0f, 0);
  stage.play(stage.walk, 0);
  stage.at(5.0);
  stage.setPhase(0.4f, 1.0f, 10);
  stage.at(15.0);
  expectSpine(stage, 2.4f);

  stage.setSpeed(1.0f, 15);
  stage.at(15.0);
  expectSpine(stage, 2.4f);
  stage.at(17.0);
  expectSpine(stage, 2.96f);

  stage.setPhase(0.7f, 0.0f, 17);
  stage.at(17.0);
  expectSpine(stage, 3.4f);

  stage.fadeTo(stage.run, 0.0f, 18);
  stage.at(18.0);
  expectSpine(stage, 6.0f);
}

// A script that sends the same state on every tick, drawn at several frame rates. What is drawn is not a resume, so
// the fade or glide goes on. The optional pause first moves the ticks on by 1000.
void repeatEveryTick(const int ticks, const std::function<void(Stage&, std::uint64_t)>& first,
                     const std::function<void(Stage&, std::uint64_t)>& repeat,
                     const std::function<void(Stage&, double)>& check)
{
  for (const bool pausedBefore : { false, true })
  {
    for (const double step : { 0.3, 1.0, 2.0 })
    {
      SCOPED_TRACE(testing::Message() << "paused before " << pausedBefore << ", ticks per frame " << step);
      Stage stage;
      static_cast<void>(stage.server.startIfNeeded(0));
      stage.setSpeed(0.0f, 0);
      stage.play(stage.walk, 0);
      stage.at(5.0);

      std::uint64_t base = 10;
      if (pausedBefore)
      {
        stage.paused();
        static_cast<void>(stage.server.resume(6, 1006));
        stage.deliver();
        stage.at(1005.0);
        base = 1010;
      }

      double view = static_cast<double>(base);
      stage.at(view);
      first(stage, base);

      for (std::uint64_t tick = base + 2; tick <= base + static_cast<std::uint64_t>(ticks); ++tick)
      {
        repeat(stage, tick);

        while (view + step <= static_cast<double>(tick - 1))
        {
          view += step;
          stage.at(view);
        }
      }

      check(stage, static_cast<double>(base));
    }
  }
}

TEST(AnimationPose, APhaseSetOnEveryTickStillGlides)
{
  repeatEveryTick(60,
    [](Stage& stage, const std::uint64_t base) {
      stage.setSpeed(1.0f, base);
      stage.setPhase(0.4f, 0.3f, base + 1);
    },
    [](Stage& stage, const std::uint64_t tick) { stage.setPhase(0.4f, 0.3f, tick); },
    [](Stage& stage, const double base) {
      // The view trails the state it was sent by a glide's length, and catches up once they stop.
      stage.at(base + 61.0);
      expectSpine(stage, 3.4f);
      stage.at(base + 64.0);
      expectSpine(stage, 3.6f);
    });
}

TEST(AnimationPose, ASpeedSetOnEveryTickLetsTheFadeEnd)
{
  repeatEveryTick(11,
    [](Stage& stage, const std::uint64_t base) { stage.fadeTo(stage.run, 1.0f, base + 1); },
    [](Stage& stage, const std::uint64_t tick) { stage.setSpeed(0.0f, tick); },
    [](Stage& stage, const double base) {
      stage.at(base + 11.0);
      expectSpine(stage, 6.0f);
    });
}

TEST(AnimationPose, AFadeAndAGlideGoOnAfterAPause)
{
  const auto start = [](Stage& stage) {
    static_cast<void>(stage.server.startIfNeeded(0));
    stage.play(stage.walk, 0);
    stage.at(5.0);
    stage.fadeTo(stage.run, 1.0f, 12);
    stage.setPhase(0.5f, 1.0f, 14);
    stage.at(16.0);
  };

  Stage straight;
  start(straight);
  Stage paused;
  start(paused);

  paused.paused();
  static_cast<void>(paused.server.resume(17, 1000));
  paused.deliver();
  paused.at(16.0);
  expectSpine(paused, straight.spineX());

  for (const double tick : { 16.0, 16.5, 19.0, 23.0, 26.0 })
  {
    SCOPED_TRACE(tick);
    straight.at(tick);
    paused.at(tick + 983.0);
    expectSpine(paused, straight.spineX());
  }
}

TEST(AnimationPose, AFinishedFadeStaysFinishedAfterAPause)
{
  Stage stage;
  static_cast<void>(stage.server.startIfNeeded(0));
  stage.play(stage.walk, 0);
  stage.at(5.0);
  stage.fadeTo(stage.run, 1.0f, 12);
  stage.at(25.0);

  stage.paused();
  static_cast<void>(stage.server.resume(27, 1000));
  stage.deliver();
  // Drawn behind the server, so on a tick that the fade would still have covered.
  stage.at(990.0);
  expectSpine(stage, 8.0f);
}

TEST(AnimationPose, StopFadesToRestAndAPlayFromRestFadesIn)
{
  Stage stage;
  stage.setSpeed(0.0f, 0);
  stage.play(stage.walk, 0, 0.5f);
  stage.at(5.0);

  stage.server.stop(1.0f, 10);
  stage.deliver();
  stage.at(15.0);
  expectSpine(stage, 2.5f);
  stage.at(20.0);
  expectSpine(stage, 2.0f);

  stage.fadeTo(stage.walk, 1.0f, 30, 0.5f);
  stage.at(35.0);
  expectSpine(stage, 2.5f);
  stage.at(40.0);
  expectSpine(stage, 3.0f);
}

TEST(AnimationPose, AViewThatFirstSeesAFadeShowsTheNewClip)
{
  Stage stage;
  stage.play(stage.walk, 0);
  stage.fadeTo(stage.run, 1.0f, 10);

  stage.at(15.0);
  expectSpine(stage, 8.0f);
}

TEST(AnimationPose, FadesAndGlidesDoNotDependOnTheFrameRate)
{
  std::vector<float> expected;

  for (const double step : { 1.0, 0.3, 2.5 })
  {
    SCOPED_TRACE(step);
    Stage stage;
    stage.play(stage.walk, 0);
    stage.at(5.0);
    stage.fadeTo(stage.run, 1.0f, 12);
    stage.fadeTo(stage.walk, 1.0f, 17);
    stage.setPhase(0.5f, 0.8f, 20);

    std::vector<float> shown;
    double tick = 5.0;
    for (const double common : { 18.0, 21.0, 24.0, 30.0 })
    {
      while (tick + step < common)
      {
        tick += step;
        stage.at(tick);
      }

      tick = common;
      stage.at(tick);
      shown.push_back(stage.spineX());
    }

    if (expected.empty())
    {
      expected = shown;
    }

    for (std::size_t i = 0; i < shown.size(); ++i)
    {
      EXPECT_NEAR(shown[i], expected[i], 1e-4f) << i;
    }
  }
}

TEST(AnimationPose, AFadeLastsThroughAModelSwapAndAPausedViewButNotAStop)
{
  Stage stage;
  stage.setSpeed(0.0f, 0);
  stage.play(stage.walk, 0, 0.5f);
  stage.at(5.0);
  stage.fadeTo(stage.run, 1.0f, 10, 0.5f);
  stage.at(15.0);
  expectSpine(stage, 5.5f);
  const auto* data = stage.playback.pose().data();

  stage.paused();
  expectSpine(stage, 5.5f);

  // From here what fades out is a kept pose.
  stage.fadeTo(stage.walk, 1.0f, 15, 0.5f);
  stage.at(20.0);
  expectSpine(stage, 4.25f);
  EXPECT_EQ(stage.playback.pose().data(), data);

  stage.useModel({ rigBone("hips", -1, { 1.0f, 0.0f, 0.0f }, quarterTurn), rigBone("arm", 0, { 0.0f, 3.0f, 0.0f }),
                   rigBone("spine", 0, { 2.0f, 0.0f, 0.0f }) });
  stage.at(20.0);
  expectSpine(stage, 4.25f);

  stage.update({ .stopped = true });
  expectSpine(stage, 2.0f);
  stage.at(21.0);
  expectSpine(stage, 3.0f);
}

TEST(AnimationPose, AKeptPoseIsNotUsedOnAnotherSkeleton)
{
  Stage stage;
  const auto other = makeSkeletonRecord(uuids::uuid::from_string("11234567-89ab-4def-8123-456789abcdef").value(),
                                        testSkeleton());
  stage.registry.registerAsset(other);

  stage.setSpeed(0.0f, 0);
  stage.play(stage.walk, 0, 0.5f);
  stage.at(5.0);
  stage.fadeTo(stage.run, 1.0f, 10, 0.5f);
  stage.at(12.0);
  stage.fadeTo(stage.walk, 1.0f, 15, 0.5f);
  stage.at(18.0);
  EXPECT_GT(stage.spineX(), 3.5f);

  stage.rig = matchRigSkeleton(stage.registry.skeleton(other.uuid), stage.bones);
  stage.at(18.0);
  expectSpine(stage, 3.0f);
}

TEST(AnimationPose, AStoppedRigShowsThePreviewedClipUntilItIsTakenAway)
{
  Stage stage;
  const auto preview = [&stage](const uuids::uuid& clip, const float phase) {
    stage.update({ .stopped = true, .shown = std::nullopt, .preview = ClipPreview{ clip, phase } });
  };

  preview(stage.walk, 0.5f);
  expectSpine(stage, 3.0f);

  // The end, and not looped back to the start.
  preview(stage.walk, 1.0f);
  expectSpine(stage, 4.0f);
  preview(stage.walk, 7.0f);
  expectSpine(stage, 4.0f);
  preview(stage.walk, -1.0f);
  expectSpine(stage, 2.0f);
  preview(stage.walk, std::numeric_limits<float>::quiet_NaN());
  expectSpine(stage, 2.0f);

  preview(stage.walk, 0.5f);
  preview(uuids::uuid{}, 0.5f);
  expectSpine(stage, 2.0f);

  preview(stage.walk, 0.5f);
  preview(model, 0.5f);
  expectSpine(stage, 2.0f);

  preview(stage.walk, 0.5f);
  stage.update({});
  expectSpine(stage, 2.0f);
}

TEST(AnimationPose, APreviewNeedsNoAnimator)
{
  Stage stage;
  stage.playback.update({ .stopped = true, .shown = std::nullopt, .preview = ClipPreview{ stage.walk, 0.5f } },
                        nullptr, stage.registry, stage.bindings, stage.rig, stage.bones);

  expectSpine(stage, 3.0f);
}

TEST(AnimationPose, APreviewIsIgnoredWhileTheSceneRuns)
{
  Stage stage;
  stage.play(stage.walk, 0);

  stage.update({ .stopped = false, .shown = ShownTick{ 5.0, tickSeconds },
                 .preview = ClipPreview{ stage.walk, 1.0f } });

  expectSpine(stage, 3.0f);
}

TEST(AnimationPose, APreviewIsIgnoredWhileTheSceneRunsWithoutAnAnimator)
{
  Stage stage;
  const auto update = [&stage](const bool stopped) {
    stage.playback.update({ .stopped = stopped, .shown = std::nullopt, .preview = ClipPreview{ stage.walk, 1.0f } },
                          nullptr, stage.registry, stage.bindings, stage.rig, stage.bones);
  };

  update(true);
  expectSpine(stage, 4.0f);

  update(false);
  expectSpine(stage, 2.0f);
}

TEST(AnimationPose, APreviewNeverWritesTheAnimator)
{
  Stage stage;
  stage.play(stage.walk, 3);
  const auto serialized = stage.view.serialize().dump();
  net::Message before(net::MessageType::undefined);
  stage.view.pack(before);

  stage.update({ .stopped = true, .shown = std::nullopt, .preview = ClipPreview{ stage.huge, 0.5f } });
  stage.update({ .stopped = true, .shown = std::nullopt, .preview = ClipPreview{ stage.walk, 0.5f } });
  expectSpine(stage, 3.0f);

  net::Message after(net::MessageType::undefined);
  stage.view.pack(after);
  EXPECT_EQ(stage.view.serialize().dump(), serialized);
  EXPECT_TRUE(std::ranges::equal(after.bytes(), before.bytes()));
}

TEST(AnimationPose, APreviewDuringAFadeShowsItsClipAlone)
{
  Stage stage;
  stage.play(stage.walk, 0);
  stage.at(5.0);
  stage.fadeTo(stage.run, 1.0f, 12);
  stage.at(15.0);

  stage.update({ .stopped = true, .shown = std::nullopt, .preview = ClipPreview{ stage.walk, 0.5f } });
  expectSpine(stage, 3.0f);
}
