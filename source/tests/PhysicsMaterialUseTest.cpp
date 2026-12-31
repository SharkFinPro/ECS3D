#include <objects/Object.h>
#include <AssetDragDrop.h>
#include <PhysicsMaterialUse.h>
#include <assets/PhysicsMaterial.h>
#include <objects/components/collisions/BoxCollider.h>
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>
#include <memory>

namespace {
  const auto materialUUID = uuids::uuid::from_string("66666666-6666-6666-6666-666666666666").value();
  const auto modelUUID = uuids::uuid::from_string("88888888-8888-8888-8888-888888888888").value();

  void addAssets(AssetRegistry& registry)
  {
    registry.registerAsset({ .uuid = materialUUID, .type = AssetType::PhysicsMaterial, .path = "Ice",
                             .body = PhysicsMaterial{}.serialize().dump() });
    registry.registerAsset({ .uuid = modelUUID, .type = AssetType::Model, .path = "assets/models/a.glb" });
  }
}

TEST(PhysicsMaterialUse, OnlyARegisteredPhysicsMaterialApplies)
{
  AssetRegistry registry;
  addAssets(registry);

  EXPECT_TRUE(physicsMaterialUse::applies(&registry, materialUUID));
  EXPECT_FALSE(physicsMaterialUse::applies(&registry, modelUUID));
  EXPECT_FALSE(physicsMaterialUse::applies(&registry, uuids::uuid{}));
  EXPECT_FALSE(physicsMaterialUse::applies(nullptr, materialUUID));

  registry.removeAsset(materialUUID);
  EXPECT_FALSE(physicsMaterialUse::applies(&registry, materialUUID));
}

TEST(PhysicsMaterialUse, TheBodysNoteFollowsItsOwnColliderOnly)
{
  AssetRegistry registry;
  addAssets(registry);
  const auto collider = std::make_shared<BoxCollider>();
  collider->setMaterial(materialUUID);
  const auto parent = std::make_shared<Object>(std::vector<std::shared_ptr<Component>>{ collider }, "Parent");
  const auto child = std::make_shared<Object>(std::vector<std::shared_ptr<Component>>{}, "Child");
  child->setParent(parent);

  EXPECT_TRUE(physicsMaterialUse::onOwnCollider(&registry, *parent));
  EXPECT_FALSE(physicsMaterialUse::onOwnCollider(&registry, *child));

  registry.removeAsset(materialUUID);
  EXPECT_FALSE(physicsMaterialUse::onOwnCollider(&registry, *parent));
}

TEST(PhysicsMaterialUse, ASlotWithoutARecordSaysWhy)
{
  EXPECT_STREQ(assetDragDrop::emptySlotName(uuids::uuid{}, false, "Missing material"), "None");
  EXPECT_STREQ(assetDragDrop::emptySlotName(materialUUID, false, "Missing material"), "Missing material");
  EXPECT_STREQ(assetDragDrop::emptySlotName(materialUUID, true, "Missing material"), "Mixed");
}
