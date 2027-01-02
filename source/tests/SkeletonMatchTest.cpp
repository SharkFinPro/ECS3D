#include <gtest/gtest.h>

#include "animation/SkeletonMatch.h"
#include <glm/gtc/quaternion.hpp>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace {
  const glm::quat quarterTurn{0.70710677f, 0.0f, 0.70710677f, 0.0f};

  std::vector<Bone> bones()
  {
    return {
      {.name = "root", .parent = -1, .rest = {}},
      {.name = "left", .parent = 0, .rest = {.rotation = quarterTurn, .translation = {1.0f, 0.0f, 0.0f}}},
      {.name = "right", .parent = 0, .rest = {.translation = {-1.0f, 0.0f, 0.0f}, .scale = 2.0f}}
    };
  }

  Skeleton skeleton(std::vector<Bone> from)
  {
    return Skeleton::create(std::move(from)).value();
  }
}

TEST(SkeletonMatch, IgnoresOrderSignAndNoise)
{
  auto other = bones();
  std::swap(other[1], other[2]);
  other[2].rest.rotation = -other[2].rest.rotation;
  other[1].rest.translation.x += 1e-6f;
  other[1].rest.scale += 1e-6f;

  EXPECT_TRUE(bonesMatch(skeleton(bones()), skeleton(other)));
}

TEST(SkeletonMatch, SeesEachDifference)
{
  const std::vector<std::pair<const char*, std::function<void(std::vector<Bone>&)>>> changes = {
    {"rotation", [](auto& changed) { changed[1].rest.rotation = glm::quat{1.0f, 0.0f, 0.0f, 0.0f}; }},
    {"translation", [](auto& changed) { changed[1].rest.translation.x += 0.01f; }},
    {"scale", [](auto& changed) { changed[2].rest.scale = 2.01f; }},
    {"parent", [](auto& changed) { changed[2].parent = 1; }},
    {"name", [](auto& changed) { changed[2].name = "tail"; }},
    {"count", [](auto& changed) { changed.pop_back(); }}
  };

  const auto original = skeleton(bones());
  ASSERT_TRUE(bonesMatch(original, skeleton(bones())));
  for (const auto& [what, change] : changes)
  {
    auto changed = bones();
    change(changed);
    EXPECT_FALSE(bonesMatch(original, skeleton(changed))) << what;
    EXPECT_FALSE(bonesMatch(skeleton(changed), original)) << what;
  }
}

TEST(SkeletonMatch, ScalesTheTranslationToleranceWithTheRig)
{
  auto large = bones();
  large[1].rest.translation.x = 100.0f;

  auto near = large;
  near[1].rest.translation.x += 0.005f;
  EXPECT_TRUE(bonesMatch(skeleton(large), skeleton(near)));

  auto far = large;
  far[1].rest.translation.x += 0.02f;
  EXPECT_FALSE(bonesMatch(skeleton(large), skeleton(far)));
}

TEST(SkeletonMatch, AllowsOnlyASmallTurn)
{
  const auto turned = [](const float radians) {
    auto changed = bones();
    changed[1].rest.rotation = glm::quat{1.0f, 0.0f, 0.0f, 0.0f};
    changed[2].rest.rotation = glm::angleAxis(radians, glm::vec3{1.0f, 0.0f, 0.0f});

    return skeleton(changed);
  };

  EXPECT_TRUE(bonesMatch(turned(0.0f), turned(0.001f)));
  EXPECT_FALSE(bonesMatch(turned(0.0f), turned(0.01f)));
}

TEST(SkeletonMatch, ListsTheBonesAClipMovesThatAreMissing)
{
  const AnimationClip clip{.name = "wave", .tracks = {{.bone = "tail"}, {.bone = "left"}, {.bone = "ear"}}};

  EXPECT_EQ(bonesMissing(clip, skeleton(bones())), (std::vector<std::string>{"tail", "ear"}));
}
