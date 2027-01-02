#include <gtest/gtest.h>

#include "AnimationAssetDetails.h"

#include <string>
#include <utility>
#include <vector>
#include <uuid.h>

namespace {
  const uuids::uuid owner = uuids::uuid::from_string("01234567-89ab-4def-8123-456789abcdef").value();

  Skeleton testSkeleton()
  {
    return Skeleton::create({ { "hips", -1, {} }, { "spine", 0, {} }, { "arm", 1, {} }, { "leg", 0, {} } }).value();
  }

  void addModel(AssetRegistry& registry, const uuids::uuid& uuid, const std::string& path)
  {
    registry.registerAsset(AssetRecord{ .uuid = uuid, .type = AssetType::Model, .path = path });
  }

  uuids::uuid addSkeleton(AssetRegistry& registry)
  {
    const auto record = makeSkeletonRecord(owner, testSkeleton());
    registry.registerAsset(record);

    return record.uuid;
  }

  uuids::uuid addClip(AssetRegistry& registry)
  {
    const AnimationClip clip{ .name = "walk", .duration = 1.2f, .sampleRate = 1.0f,
                              .tracks = { { .bone = "spine", .translations = { { 1.0f, 0.0f, 0.0f } } },
                                          { .bone = "leg", .scales = { 2.0f } },
                                          { .bone = "arm" },
                                          { .bone = "tail", .scales = { 2.0f } } } };
    const auto record = makeClipRecord(owner, clip);
    registry.registerAsset(record);

    return record.uuid;
  }
}

TEST(AnimationAssetDetailsTest, OnlyBonesOfTheSkeletonWithASampleAreAnimated)
{
  AssetRegistry registry;
  const auto skeleton = addSkeleton(registry);
  const auto clip = addClip(registry);

  EXPECT_EQ(animationAssetDetails::animatedBoneCount(registry.skeleton(skeleton)->skeleton,
                                                     registry.animationClip(clip)->clip), 2u);
}

TEST(AnimationAssetDetailsTest, TheBoneTreeListsRootsAndChildren)
{
  const auto tree = animationAssetDetails::boneTree(testSkeleton());

  EXPECT_EQ(tree.roots, (std::vector<std::size_t>{ 0 }));
  ASSERT_EQ(tree.children.size(), 4u);
  EXPECT_EQ(tree.children[0], (std::vector<std::size_t>{ 1, 3 }));
  EXPECT_EQ(tree.children[1], (std::vector<std::size_t>{ 2 }));
  EXPECT_TRUE(tree.children[2].empty());
}

TEST(AnimationAssetDetailsTest, TilesSummarizeSkeletonsAndClipsOnly)
{
  AssetRegistry registry;
  const auto skeleton = addSkeleton(registry);
  const auto clip = addClip(registry);
  addModel(registry, owner, "y.glb");

  EXPECT_EQ(animationAssetDetails::tileSummary(registry, skeleton), "4 bones");
  EXPECT_EQ(animationAssetDetails::tileSummary(registry, clip), "1.20 s, 2 bones");
  EXPECT_EQ(animationAssetDetails::tileSummary(registry, owner), "");
  EXPECT_EQ(animationAssetDetails::boneCountText(1), "1 bone");
}
