#include <gtest/gtest.h>

#include "TestScene.h"

#include "animation/AnimationClip.h"
#include "animation/BoneSampling.h"
#include "animation/PoseMath.h"
#include "animation/Skeleton.h"

#include <glm/gtc/constants.hpp>
#include <cmath>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

namespace {
  const glm::quat identity{1.0f, 0.0f, 0.0f, 0.0f};
  const float half = std::sqrt(0.5f);
  // Quarter turns about y and z.
  const glm::quat quarterY{half, 0.0f, half, 0.0f};
  const glm::quat quarterZ{half, 0.0f, 0.0f, half};

  void expectRotation(const glm::quat& actual, const glm::quat& expected)
  {
    // A quaternion and its negative are one rotation.
    EXPECT_NEAR(std::abs(glm::dot(actual, expected)), 1.0f, 1e-5f);
    EXPECT_NEAR(glm::length(actual), 1.0f, 1e-5f);
  }

  void expectTransform(const BoneTransform& actual, const BoneTransform& expected)
  {
    expectRotation(actual.rotation, expected.rotation);
    fixtures::expectNear(actual.translation, expected.translation);
    EXPECT_NEAR(actual.scale, expected.scale, 1e-5f);
  }

  Skeleton makeSkeleton(std::vector<Bone> bones)
  {
    return Skeleton::create(std::move(bones)).value();
  }

  Skeleton oneBone()
  {
    return makeSkeleton({{.name = "hip", .parent = -1, .rest = {.translation = {7.0f, 8.0f, 9.0f}, .scale = 3.0f}}});
  }

  // Samples at 0, 1/30 and 0.05 seconds, so the last interval is half as long as the first.
  AnimationClip slide()
  {
    return {
      .name = "slide",
      .duration = 0.05f,
      .sampleRate = 30.0f,
      .tracks = {{.bone = "hip",
                  .rotations = {},
                  .translations = {{0.0f, 0.0f, 0.0f}, {10.0f, 0.0f, 0.0f}, {20.0f, 0.0f, 0.0f}},
                  .scales = {1.0f, 2.0f, 4.0f}}}
    };
  }

  BoneTransform sample(const AnimationClip& clip, const float seconds, const bool loop = false)
  {
    Pose pose;
    samplePose(clip, bindClip(clip, oneBone()), seconds, loop, pose);
    return pose.at(0);
  }

  void expectSlid(const float seconds, const bool loop, const float x, const float scale)
  {
    SCOPED_TRACE(seconds);
    const auto result = sample(slide(), seconds, loop);
    EXPECT_NEAR(result.translation.x, x, 1e-4f);
    EXPECT_NEAR(result.scale, scale, 1e-4f);
  }
}

TEST(PoseMath, SamplesAtBetweenAndPastTheSamples)
{
  expectSlid(0.0f, false, 0.0f, 1.0f);
  expectSlid(1.0f / 60.0f, false, 5.0f, 1.5f);
  expectSlid(1.0f / 30.0f, false, 10.0f, 2.0f);
  expectSlid(0.05f, false, 20.0f, 4.0f);
}

TEST(PoseMath, TheLastIntervalEndsAtTheDuration)
{
  expectSlid(0.05f * 5.0f / 6.0f, false, 15.0f, 3.0f);
}

TEST(PoseMath, ClampsWhenNotLooping)
{
  expectSlid(-1.0f, false, 0.0f, 1.0f);
  expectSlid(1.0f, false, 20.0f, 4.0f);
}

TEST(PoseMath, WrapsWhenLooping)
{
  expectSlid(0.05f + 1.0f / 60.0f, true, 5.0f, 1.5f);
  expectSlid(1.0f / 60.0f - 0.1f, true, 5.0f, 1.5f);
  // Too little below 0 to stay apart from the duration, so it is the start.
  expectSlid(-1e-30f, true, 0.0f, 1.0f);
}

TEST(PoseMath, SamplesTheStartForATimeThatIsNotFinite)
{
  expectSlid(std::numeric_limits<float>::quiet_NaN(), true, 0.0f, 1.0f);
  expectSlid(std::numeric_limits<float>::infinity(), false, 0.0f, 1.0f);
}

TEST(PoseMath, StaysInRangeForAClipThatIsNotSound)
{
  auto clip = slide();
  for (const float rate : {0.0f, -30.0f, 1e9f, std::numeric_limits<float>::quiet_NaN()})
  {
    clip.sampleRate = rate;
    const float x = sample(clip, 0.03f).translation.x;
    EXPECT_GE(x, 0.0f) << rate;
    EXPECT_LE(x, 20.0f) << rate;
  }

  clip.sampleRate = 30.0f;
  clip.duration = -1.0f;
  EXPECT_NEAR(sample(clip, 0.03f, true).translation.x, 0.0f, 1e-4f);
}

TEST(PoseMath, HoldsAConstantChannelAndKeepsRestWithoutOne)
{
  auto clip = slide();
  clip.tracks[0].translations = {{1.0f, 2.0f, 3.0f}};
  clip.tracks[0].scales.clear();

  const auto result = sample(clip, 0.03f);

  fixtures::expectNear(result.translation, {1.0f, 2.0f, 3.0f});
  EXPECT_FLOAT_EQ(result.scale, 3.0f);
  expectRotation(result.rotation, identity);
}

TEST(PoseMath, TurnsTheShortWayBetweenOppositeHemispheres)
{
  auto clip = slide();
  clip.tracks[0].rotations = {identity, -quarterY, -quarterY};

  const float eighth = glm::quarter_pi<float>();
  expectRotation(sample(clip, 1.0f / 60.0f).rotation, glm::angleAxis(eighth, glm::vec3(0.0f, 1.0f, 0.0f)));
}

TEST(PoseMath, NormalizesAConstantRotation)
{
  auto clip = slide();
  clip.tracks[0].rotations = {quarterY * 1.004f};

  expectRotation(sample(clip, 0.0f).rotation, quarterY);
}

TEST(PoseMath, MatchesTracksToBonesByName)
{
  const auto skeleton = makeSkeleton({
    {.name = "hip", .parent = -1, .rest = {}},
    {.name = "knee", .parent = 0, .rest = {.translation = {0.0f, 5.0f, 0.0f}}},
    {.name = "foot", .parent = 1, .rest = {}}
  });
  const AnimationClip clip{
    .name = {},
    .duration = 0.0f,
    .sampleRate = 30.0f,
    .tracks = {{.bone = "foot", .rotations = {}, .translations = {glm::vec3(3.0f)}, .scales = {}},
               {.bone = "tail", .rotations = {}, .translations = {glm::vec3(9.0f)}, .scales = {}},
               {.bone = "hip", .rotations = {}, .translations = {glm::vec3(1.0f)}, .scales = {}}}
  };

  Pose pose;
  samplePose(clip, bindClip(clip, skeleton), 0.0f, false, pose);

  ASSERT_EQ(pose.size(), 3u);
  fixtures::expectNear(pose[0].translation, glm::vec3(1.0f));
  fixtures::expectNear(pose[1].translation, {0.0f, 5.0f, 0.0f});
  fixtures::expectNear(pose[2].translation, glm::vec3(3.0f));
}

TEST(PoseMath, SamplingIntoASizedPoseDoesNotReallocate)
{
  const auto clip = slide();
  const auto binding = bindClip(clip, oneBone());
  Pose pose;
  samplePose(clip, binding, 0.0f, false, pose);
  const auto* data = pose.data();

  samplePose(clip, binding, 0.05f, false, pose);

  EXPECT_EQ(pose.data(), data);
  EXPECT_NEAR(pose[0].translation.x, 20.0f, 1e-4f);
}

TEST(PoseMath, BlendsByWeight)
{
  const Pose a{{.rotation = identity, .translation = {0.0f, 0.0f, 0.0f}, .scale = 1.0f}};
  const Pose b{{.rotation = -quarterY, .translation = {2.0f, 4.0f, 6.0f}, .scale = 3.0f}, {}};
  const BoneTransform middle{.rotation = glm::angleAxis(glm::quarter_pi<float>(), glm::vec3(0.0f, 1.0f, 0.0f)),
                             .translation = {1.0f, 2.0f, 3.0f},
                             .scale = 2.0f};

  Pose out;
  for (const auto& [weight, expected] : {std::pair{0.0f, a[0]}, std::pair{0.5f, middle}, std::pair{1.0f, b[0]},
                                         std::pair{-2.0f, a[0]}, std::pair{2.0f, b[0]},
                                         std::pair{std::numeric_limits<float>::quiet_NaN(), a[0]}})
  {
    SCOPED_TRACE(weight);
    blendPoses(a, b, weight, out);
    ASSERT_EQ(out.size(), 1u);
    expectTransform(out[0], expected);
  }

  Pose inPlace = a;
  blendPoses(inPlace, b, 0.5f, inPlace);
  ASSERT_EQ(inPlace.size(), 1u);
  expectTransform(inPlace[0], middle);
}

TEST(PoseMath, ResolvesBonesThroughTheirParents)
{
  const auto skeleton = makeSkeleton({
    {.name = "hip", .parent = -1, .rest = {}},
    {.name = "knee", .parent = 0, .rest = {}},
    {.name = "foot", .parent = 1, .rest = {}},
    {.name = "prop", .parent = -1, .rest = {}}
  });
  const Pose local{
    {.rotation = quarterZ, .translation = {1.0f, 0.0f, 0.0f}, .scale = 2.0f},
    {.rotation = quarterY, .translation = {1.0f, 0.0f, 0.0f}, .scale = 3.0f},
    {.rotation = identity, .translation = {0.0f, 0.0f, 1.0f}, .scale = 0.5f},
    {.rotation = identity, .translation = {4.0f, 5.0f, 6.0f}, .scale = 1.0f}
  };

  std::vector<BoneTransform> model;
  resolveModelPose(skeleton, local, model);

  ASSERT_EQ(model.size(), 4u);
  const glm::quat both{0.5f, -0.5f, 0.5f, 0.5f};
  expectTransform(model[0], local[0]);
  expectTransform(model[1], {.rotation = both, .translation = {1.0f, 2.0f, 0.0f}, .scale = 6.0f});
  // The knee turns its +z to +x and then to +y.
  expectTransform(model[2], {.rotation = both, .translation = {1.0f, 8.0f, 0.0f}, .scale = 3.0f});
  expectTransform(model[3], local[3]);

  resolveModelPose(skeleton, Pose(local.begin(), local.begin() + 2), model);
  EXPECT_EQ(model.size(), 2u);
}

namespace {
  // Two roots, one with a chain of bones below it, and a clip that leaves some of them without a track.
  std::shared_ptr<const BoundClip> makeKick()
  {
    const auto skeleton = std::make_shared<const SkeletonAsset>(SkeletonAsset{
      .model = {},
      .skeleton = makeSkeleton({
        {.name = "hip", .parent = -1, .rest = {.translation = {1.0f, 0.0f, 0.0f}}},
        {.name = "prop", .parent = -1, .rest = {.rotation = quarterZ, .translation = {4.0f, 5.0f, 6.0f}}},
        {.name = "knee", .parent = 0, .rest = {.rotation = quarterY, .translation = {0.0f, 2.0f, 0.0f}, .scale = 2.0f}},
        {.name = "foot", .parent = 2, .rest = {.translation = {0.0f, 0.0f, 1.0f}}},
        {.name = "toe", .parent = 3, .rest = {.translation = {0.5f, 0.0f, 0.0f}}}
      })
    });
    const auto clip = std::make_shared<const AnimationClipAsset>(AnimationClipAsset{
      .skeleton = {},
      .clip = {.name = "kick",
               .duration = 0.05f,
               .sampleRate = 30.0f,
               .tracks = {{.bone = "foot",
                           .rotations = {identity, quarterZ, quarterY},
                           .translations = {{0.0f, 0.0f, 1.0f}, {0.0f, 1.0f, 1.0f}, {2.0f, 1.0f, 1.0f}},
                           .scales = {1.0f, 2.0f, 0.5f}},
                          {.bone = "hip",
                           .rotations = {identity, quarterY, quarterZ},
                           .translations = {{0.0f, 0.0f, 0.0f}, {10.0f, 0.0f, 0.0f}, {20.0f, 0.0f, 0.0f}},
                           .scales = {3.0f}},
                          {.bone = "toe", .rotations = {quarterZ}, .translations = {}, .scales = {}}}}
    });

    return ClipBindings().get(clip, skeleton);
  }

  // What a view draws: every bone sampled, then placed through its parents.
  std::vector<BoneTransform> wholePose(const BoundClip& bound, const bool playing, const AnimationState& state,
                                       const double tick, const float tickSeconds)
  {
    const auto& clip = bound.clip->clip;
    const auto& skeleton = bound.skeleton->skeleton;

    Pose local;
    if (playing)
    {
      const float phase = phaseAt(state, tick, tickSeconds, clip.duration);
      samplePose(clip, bound.binding, phase * clip.duration, state.loop, local);
    }
    else
    {
      for (const auto& bone : skeleton.getBones())
      {
        local.push_back(bone.rest);
      }
    }

    std::vector<BoneTransform> model;
    resolveModelPose(skeleton, local, model);
    return model;
  }
}

TEST(PoseMath, OneBoneMatchesTheWholePose)
{
  const auto bound = makeKick();
  const auto& skeleton = bound->skeleton->skeleton;
  const auto& bones = skeleton.getBones();
  const float tickSeconds = 1.0f / 60.0f;

  // Inside each interval, past the end, and before the start.
  for (const bool playing : {true, false})
  {
    for (const bool loop : {true, false})
    {
      for (const double tick : {90.0, 100.0, 100.5, 101.0, 102.5, 103.0, 104.0, 130.0})
      {
        SCOPED_TRACE(testing::Message() << "playing " << playing << " loop " << loop << " tick " << tick);
        const AnimationState state{.startTick = 100, .startPhase = 0.1f, .loop = loop};
        const auto model = wholePose(*bound, playing, state, tick, tickSeconds);
        ASSERT_EQ(model.size(), bones.size());

        for (std::size_t bone = 0; bone < bones.size(); ++bone)
        {
          SCOPED_TRACE(bones[bone].name);
          const auto* played = playing ? bound.get() : nullptr;
          expectTransform(boneAt(skeleton, played, state, tick, tickSeconds, bone), model[bone]);
        }
      }
    }
  }

  expectTransform(boneAt(skeleton, bound.get(), {}, 0.0, tickSeconds, bones.size()), {});
}
