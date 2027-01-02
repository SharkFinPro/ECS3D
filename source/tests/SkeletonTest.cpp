#include <gtest/gtest.h>

#include "animation/BoneMask.h"
#include "animation/Skeleton.h"

#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace {
  constexpr float notANumber = std::numeric_limits<float>::quiet_NaN();
  constexpr float infinity = std::numeric_limits<float>::infinity();

  std::vector<Bone> chain()
  {
    return {
      {.name = "hip", .parent = -1, .rest = {}},
      {.name = "knee", .parent = 0, .rest = {.translation = {0.0f, -1.0f, 0.0f}}},
      {.name = "foot", .parent = 1, .rest = {.translation = {0.0f, -1.0f, 0.0f}, .scale = 0.5f}}
    };
  }

  std::vector<Bone> numbered(const std::size_t count)
  {
    std::vector<Bone> bones(count);
    for (std::size_t i = 0; i < count; ++i)
    {
      bones[i].name = "bone" + std::to_string(i);
    }

    return bones;
  }

  void expectRefused(const char* what, std::vector<Bone> bones)
  {
    std::string problem;
    EXPECT_FALSE(Skeleton::create(std::move(bones), &problem).has_value()) << what;
    EXPECT_FALSE(problem.empty()) << what;
  }
}

TEST(Skeleton, RefusesBonesThatCannotMakeOne)
{
  ASSERT_TRUE(Skeleton::create(chain()).has_value());

  const std::vector<std::pair<const char*, std::function<void(std::vector<Bone>&)>>> breakages = {
    {"no bones", [](auto& bones) { bones.clear(); }},
    {"empty name", [](auto& bones) { bones[1].name.clear(); }},
    {"duplicate name", [](auto& bones) { bones[2].name = "hip"; }},
    {"parent below -1", [](auto& bones) { bones[1].parent = -2; }},
    {"own parent", [](auto& bones) { bones[1].parent = 1; }},
    {"later parent", [](auto& bones) { bones[1].parent = 2; }},
    {"nan translation", [](auto& bones) { bones[1].rest.translation.y = notANumber; }},
    {"infinite scale", [](auto& bones) { bones[1].rest.scale = infinity; }},
    {"nan scale", [](auto& bones) { bones[1].rest.scale = notANumber; }},
    {"zero scale", [](auto& bones) { bones[1].rest.scale = 0.0f; }},
    {"negative scale", [](auto& bones) { bones[1].rest.scale = -1.0f; }},
    {"nan rotation", [](auto& bones) { bones[1].rest.rotation.x = notANumber; }},
    {"long rotation", [](auto& bones) { bones[1].rest.rotation.w = 1.01f; }},
    {"short rotation", [](auto& bones) { bones[1].rest.rotation.w = 0.99f; }}
  };

  for (const auto& [what, breakage] : breakages)
  {
    auto bones = chain();
    breakage(bones);
    expectRefused(what, std::move(bones));
  }
}

TEST(Skeleton, TakesAtMostMaxBones)
{
  EXPECT_TRUE(Skeleton::create(numbered(Skeleton::maxBones)).has_value());
  expectRefused("one bone over", numbered(Skeleton::maxBones + 1));
}

TEST(Skeleton, RefusesWithoutAProblemString)
{
  EXPECT_FALSE(Skeleton::create({}).has_value());
}

TEST(Skeleton, AllowsSeveralRoots)
{
  auto bones = chain();
  bones[2].parent = -1;
  EXPECT_TRUE(Skeleton::create(bones).has_value());
}

TEST(Skeleton, FindsBonesByName)
{
  const auto skeleton = Skeleton::create(chain());
  ASSERT_TRUE(skeleton.has_value());

  EXPECT_EQ(skeleton->findBone("hip"), 0);
  EXPECT_EQ(skeleton->findBone("foot"), 2);
  EXPECT_EQ(skeleton->findBone("tail"), -1);
}

TEST(Skeleton, NormalizesARotationThatIsSlightlyOff)
{
  auto bones = chain();
  bones[1].rest.rotation = {1.004f, 0.0f, 0.0f, 0.0f};

  const auto skeleton = Skeleton::create(bones);
  ASSERT_TRUE(skeleton.has_value());

  EXPECT_NEAR(skeleton->getBones()[1].rest.rotation.w, 1.0f, 1e-6f);
}

TEST(Skeleton, CreatingFromItsOwnBonesChangesNothing)
{
  auto bones = chain();
  bones[0].rest.rotation = {0.7072f, 0.7072f, 0.0f, 0.0f};
  bones[1].rest.rotation = glm::angleAxis(0.3f, glm::vec3(0.0f, 0.6f, 0.8f));

  const auto first = Skeleton::create(bones);
  ASSERT_TRUE(first.has_value());
  const auto second = Skeleton::create(first->getBones());
  ASSERT_TRUE(second.has_value());

  ASSERT_EQ(second->getBones().size(), first->getBones().size());
  for (std::size_t i = 0; i < first->getBones().size(); ++i)
  {
    EXPECT_EQ(second->getBones()[i].name, first->getBones()[i].name);
    EXPECT_EQ(second->getBones()[i].parent, first->getBones()[i].parent);
    EXPECT_EQ(second->getBones()[i].rest, first->getBones()[i].rest);
  }

  // A rotation within rounding of unit length is kept bit for bit.
  EXPECT_EQ(first->getBones()[1].rest.rotation, bones[1].rest.rotation);
}

TEST(BoneMask, TakesTheNamedBoneAndEverythingBelowIt)
{
  // The two arms are interleaved, so a subtree is not a run of indices.
  const auto skeleton = Skeleton::create({
    {.name = "hip", .parent = -1, .rest = {}}, {.name = "armL", .parent = 0, .rest = {}},
    {.name = "armR", .parent = 0, .rest = {}}, {.name = "handL", .parent = 1, .rest = {}},
    {.name = "handR", .parent = 2, .rest = {}}
  });
  ASSERT_TRUE(skeleton.has_value());

  const std::pair<const char*, std::vector<std::uint32_t>> cases[] = {
    { "", { 0, 1, 2, 3, 4 } }, { "hip", { 0, 1, 2, 3, 4 } }, { "armL", { 1, 3 } }, { "handR", { 4 } }, { "tail", {} }
  };

  for (const auto& [bone, expected] : cases)
  {
    EXPECT_EQ(bonesUnder(*skeleton, bone), expected) << bone;
  }
}
