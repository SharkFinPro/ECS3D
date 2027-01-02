#include <gtest/gtest.h>

#include <AssetDragDrop.h>
#include <assets/AssetRegistry.h>

#include <string>

namespace {
  uuids::uuid uuidFrom(const std::string& text)
  {
    return uuids::uuid::from_string(text).value();
  }

  const auto sceneUUID = uuidFrom("11111111-1111-1111-1111-111111111111");
  const auto modelUUID = uuidFrom("22222222-2222-2222-2222-222222222222");
  const auto missingUUID = uuidFrom("99999999-9999-9999-9999-999999999999");

  class AssetDragDropTest : public testing::Test
  {
  protected:
    AssetDragDropTest()
    {
      m_registry.registerAsset({ .uuid = sceneUUID, .type = AssetType::Scene, .path = "Main" });
      m_registry.registerAsset({ .uuid = modelUUID, .type = AssetType::Model, .path = "assets/models/cube.obj" });
    }

    [[nodiscard]] std::optional<uuids::uuid> resolve(const std::string& payload) const
    {
      return assetDragDrop::sceneFromPayload(payload.data(), static_cast<int>(payload.size()), m_registry);
    }

    AssetRegistry m_registry;
  };
}

TEST_F(AssetDragDropTest, RegisteredSceneResolvesToItsUUID)
{
  const auto resolved = resolve(uuids::to_string(sceneUUID));

  ASSERT_TRUE(resolved.has_value());
  EXPECT_EQ(*resolved, sceneUUID);
}

TEST_F(AssetDragDropTest, NonSceneAssetIsRejectedWhileSceneResolves)
{
  EXPECT_FALSE(resolve(uuids::to_string(modelUUID)).has_value());
  EXPECT_TRUE(resolve(uuids::to_string(sceneUUID)).has_value());
}

TEST_F(AssetDragDropTest, MalformedOrUnregisteredPayloadIsRejectedWhileSceneResolves)
{
  EXPECT_FALSE(resolve("not-a-uuid").has_value());
  EXPECT_FALSE(resolve("").has_value());
  EXPECT_FALSE(resolve(uuids::to_string(missingUUID)).has_value());
  EXPECT_FALSE(assetDragDrop::sceneFromPayload(nullptr, 36, m_registry).has_value());
  EXPECT_TRUE(resolve(uuids::to_string(sceneUUID)).has_value());
}

TEST_F(AssetDragDropTest, PayloadIsReadOnlyToItsDeclaredSize)
{
  const std::string buffer = uuids::to_string(sceneUUID) + uuids::to_string(modelUUID);

  const auto resolved = assetDragDrop::sceneFromPayload(buffer.data(), 36, m_registry);
  ASSERT_TRUE(resolved.has_value());
  EXPECT_EQ(*resolved, sceneUUID);

  EXPECT_FALSE(assetDragDrop::sceneFromPayload(buffer.data(), 72, m_registry).has_value());
}

TEST(AssetDragDropPayloadIdTest,SceneIdIsDistinctFromEveryOtherType)
{
  EXPECT_STREQ(assetDragDrop::payloadId(AssetType::Scene), assetDragDrop::scene);

  const AssetType others[] = { AssetType::Model, AssetType::Texture, AssetType::Script, AssetType::Prefab,
                               AssetType::ParticleEffect, AssetType::Audio, AssetType::PhysicsMaterial,
                               AssetType::AnimationClip };
  for (const AssetType type : others)
  {
    const char* id = assetDragDrop::payloadId(type);
    ASSERT_NE(id, nullptr);
    EXPECT_STRNE(id, assetDragDrop::scene);
  }

  EXPECT_EQ(assetDragDrop::payloadId(AssetType::Terrain), nullptr);
  EXPECT_EQ(assetDragDrop::payloadId(AssetType::Skeleton), nullptr);
  EXPECT_EQ(assetDragDrop::payloadId(AssetType::Ragdoll), nullptr);
  EXPECT_EQ(assetDragDrop::payloadId(AssetType::BlendSpace), nullptr);
  EXPECT_EQ(assetDragDrop::payloadId(AssetType::Unknown), nullptr);
}

TEST_F(AssetDragDropTest, TypeOfPayloadInvertsPayloadId)
{
  const AssetType all[] = { AssetType::Model, AssetType::Texture, AssetType::Script, AssetType::Prefab,
                            AssetType::Scene, AssetType::ParticleEffect, AssetType::Audio, AssetType::PhysicsMaterial,
                            AssetType::AnimationClip };
  for (const AssetType type : all)
  {
    EXPECT_EQ(assetDragDrop::typeOfPayload(assetDragDrop::payloadId(type)), type);
  }

  EXPECT_FALSE(assetDragDrop::typeOfPayload(nullptr).has_value());
  EXPECT_FALSE(assetDragDrop::typeOfPayload("asset_unknown").has_value());
}

TEST_F(AssetDragDropTest, SlotRecordShowsOnlyARecordOfTheSlotsType)
{
  const auto textureUUID = uuidFrom("33333333-3333-3333-3333-333333333333");
  m_registry.registerAsset({ .uuid = textureUUID, .type = AssetType::Texture, .path = "assets/textures/a.png" });

  const auto* model = assetDragDrop::slotRecord(m_registry, assetDragDrop::model, modelUUID);
  ASSERT_NE(model, nullptr);
  EXPECT_EQ(model->uuid, modelUUID);
  const auto* texture = assetDragDrop::slotRecord(m_registry, assetDragDrop::texture, textureUUID);
  ASSERT_NE(texture, nullptr);
  EXPECT_EQ(texture->uuid, textureUUID);

  const auto effectUUID = uuidFrom("44444444-4444-4444-4444-444444444444");
  m_registry.registerAsset({ .uuid = effectUUID, .type = AssetType::ParticleEffect, .path = "Spark",
                               .body = R"({"version":1,"layers":[{"name":"a","rate":10}]})" });
  const auto* effect = assetDragDrop::slotRecord(m_registry, assetDragDrop::particleEffect, effectUUID);
  ASSERT_NE(effect, nullptr);
  EXPECT_EQ(effect->uuid, effectUUID);
  EXPECT_EQ(assetDragDrop::slotRecord(m_registry, assetDragDrop::particleEffect, textureUUID), nullptr);
  EXPECT_EQ(assetDragDrop::slotRecord(m_registry, assetDragDrop::texture, effectUUID), nullptr);

  EXPECT_EQ(assetDragDrop::slotRecord(m_registry, assetDragDrop::texture, modelUUID), nullptr);
  EXPECT_EQ(assetDragDrop::slotRecord(m_registry, assetDragDrop::model, textureUUID), nullptr);
  EXPECT_EQ(assetDragDrop::slotRecord(m_registry, assetDragDrop::model, missingUUID), nullptr);
  EXPECT_EQ(assetDragDrop::slotRecord(m_registry, "asset_unknown", modelUUID), nullptr);
  EXPECT_EQ(assetDragDrop::slotRecord(m_registry, nullptr, modelUUID), nullptr);
}
