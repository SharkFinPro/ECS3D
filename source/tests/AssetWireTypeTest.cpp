#include <gtest/gtest.h>

#include "edits/AssetWireType.h"

#include <array>
#include <string>

namespace {
  constexpr std::array knownTypes{
    AssetType::Model, AssetType::Texture, AssetType::Script, AssetType::Prefab, AssetType::Scene,
    AssetType::Terrain, AssetType::Audio,
    AssetType::ParticleEffect, AssetType::PhysicsMaterial, AssetType::Skeleton, AssetType::AnimationClip,
    AssetType::Ragdoll, AssetType::BlendSpace
  };
}

TEST(AssetWireType, EveryKnownTypeRoundTripsThroughItsWireString)
{
  for (const auto type : knownTypes)
  {
    const auto wire = edits::assetTypeToWireString(type);

    EXPECT_FALSE(wire.empty());
    EXPECT_EQ(edits::assetTypeFromWireString(wire), type) << wire;
  }
}

TEST(AssetWireType, WireStringsArePinnedToTheDocumentedNames)
{
  EXPECT_EQ(edits::assetTypeToWireString(AssetType::Model), "model");
  EXPECT_EQ(edits::assetTypeToWireString(AssetType::Texture), "texture");
  EXPECT_EQ(edits::assetTypeToWireString(AssetType::Script), "script");
  EXPECT_EQ(edits::assetTypeToWireString(AssetType::Prefab), "prefab");
  EXPECT_EQ(edits::assetTypeToWireString(AssetType::Scene), "scene");
  EXPECT_EQ(edits::assetTypeToWireString(AssetType::Terrain), "terrain");
  EXPECT_EQ(edits::assetTypeToWireString(AssetType::Audio), "audio");
  EXPECT_EQ(edits::assetTypeToWireString(AssetType::Skeleton), "skeleton");
  EXPECT_EQ(edits::assetTypeToWireString(AssetType::AnimationClip), "animationClip");
  EXPECT_EQ(edits::assetTypeToWireString(AssetType::Ragdoll), "ragdoll");
  EXPECT_EQ(edits::assetTypeToWireString(AssetType::BlendSpace), "blendSpace");
}

TEST(AssetWireType, UnknownTypeHasNoWireStringAndAnUnrecognizedStringIsUnknown)
{
  EXPECT_EQ(edits::assetTypeToWireString(AssetType::Unknown), "");

  EXPECT_EQ(edits::assetTypeFromWireString(""), AssetType::Unknown);
  EXPECT_EQ(edits::assetTypeFromWireString("Model"), AssetType::Unknown);
  EXPECT_EQ(edits::assetTypeFromWireString("sound"), AssetType::Unknown);
}
