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
    uuids::uuid huge;

    Stage()
    {
      const auto skeletonRecord = makeSkeletonRecord(model, testSkeleton());
      registry.registerAsset(skeletonRecord);
      walk = add(walkClip());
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
      net::MessageReader reader(message);
      static_cast<void>(reader.read<ComponentType>());
      view.unpack(reader);
    }

    void play(const uuids::uuid& clip, const std::uint64_t tick, const float phase = 0.0f)
    {
      server.play(clip, 0.0f, phase, tick);
      deliver();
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
