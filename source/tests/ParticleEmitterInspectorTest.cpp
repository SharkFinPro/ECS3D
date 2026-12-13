#include <gtest/gtest.h>

#include "TestScene.h"
#include <AddComponentOffer.h>
#include <AssetReferences.h>
#include <ComponentRegistration.h>
#include <ComponentRegistry.h>
#include <objects/ComponentFieldDelta.h>
#include <nlohmann/json.hpp>
#include <assets/AssetRegistry.h>
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <objects/components/ParticleEmitter.h>
#include <scenes/SceneAsset.h>
#include <scenes/SceneManager.h>

#include <algorithm>
#include <memory>
#include <string>
#include <uuid.h>

namespace {
  uuids::uuid uuidFrom(const std::string& text)
  {
    return uuids::uuid::from_string(text).value();
  }

  const auto effectU = uuidFrom("aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa");
  const auto effectV = uuidFrom("bbbbbbbb-bbbb-bbbb-bbbb-bbbbbbbbbbbb");

  std::shared_ptr<Object> makeEmitterObject(const std::string& name, const uuids::uuid& effect)
  {
    auto object = std::make_shared<Object>(name);

    auto emitter = std::make_shared<ParticleEmitter>();
    emitter->setEffect(effect);
    object->addComponent(emitter);

    return object;
  }

  class ParticleEmitterReferencesTest : public testing::Test
  {
  protected:
    std::shared_ptr<ComponentRegistry> m_componentRegistry = std::make_shared<ComponentRegistry>();
    SceneManager m_sceneManager;
    AssetRegistry m_assetRegistry;
    std::shared_ptr<SceneAsset> m_scene;

    void SetUp() override
    {
      registerDataComponents(*m_componentRegistry);
      m_scene = std::make_shared<SceneAsset>(uuidFrom("11111111-1111-1111-1111-111111111111"), "Scene",
                                             m_componentRegistry);
      m_sceneManager.addScene(m_scene);
    }

    [[nodiscard]] int count(const uuids::uuid& assetUUID) const
    {
      return countAssetReferences(m_sceneManager, m_assetRegistry, assetUUID);
    }
  };
}

TEST(ParticleEmitterOffer, IsOfferedUntilTheObjectHasAnEmitter)
{
  const auto scene = fixtures::makeScene();
  const auto object = fixtures::addObject(scene, "Sparks");

  const auto entry = std::ranges::find(addComponentOffer::entries, ComponentType::particleEmitter,
                                       &addComponentOffer::Entry::checkType);
  ASSERT_NE(entry, addComponentOffer::entries.end());
  EXPECT_STREQ(entry->key, "ParticleEmitter");

  EXPECT_TRUE(addComponentOffer::isOffered(*object, *entry));

  const auto created = scene.componentRegistry->create(entry->key);
  ASSERT_NE(created, nullptr);
  EXPECT_EQ(created->getType(), ComponentType::particleEmitter);

  object->addComponent(created);
  EXPECT_FALSE(addComponentOffer::isOffered(*object, *entry));
}

TEST_F(ParticleEmitterReferencesTest, CountsAnEmitterEffectOnASceneObject)
{
  m_scene->getObjectManager()->addObject(makeEmitterObject("Sparks", effectU));

  EXPECT_EQ(count(effectU), 1);
  EXPECT_EQ(count(effectV), 0);
}

TEST_F(ParticleEmitterReferencesTest, AnEmitterWithNoEffectCountsForNothing)
{
  m_scene->getObjectManager()->addObject(makeEmitterObject("Sparks", effectU));
  m_scene->getObjectManager()->addObject(makeEmitterObject("Empty", uuids::uuid{}));

  EXPECT_EQ(count(effectU), 1);
  EXPECT_EQ(count(uuids::uuid{}), 0);
}

TEST_F(ParticleEmitterReferencesTest, CountsAnEmitterInsideAPrefabBody)
{
  AssetRecord record;
  record.uuid = uuidFrom("44444444-4444-4444-4444-444444444444");
  record.type = AssetType::Prefab;
  record.path = "Prefab";
  record.body = makeEmitterObject("Body", effectU)->serialize().dump();
  m_assetRegistry.registerAsset(record);

  EXPECT_EQ(count(effectU), 1);
  EXPECT_EQ(count(effectV), 0);
}

TEST(ParticleEmitterMultiSelect, AMixedEffectIsReassertedWhenThePrimaryDoesNotChange)
{
  const auto reasserted = componentFieldDelta::reassertedMixedKeys({ "effect", "speed" });

  EXPECT_NE(std::ranges::find(reasserted, "effect"), reasserted.end());
  EXPECT_EQ(std::ranges::find(reasserted, "speed"), reasserted.end());
}

TEST(ParticleEmitterMultiSelect, ClearingANilPrimaryClearsTheOtherObject)
{
  ParticleEmitter primary;
  ParticleEmitter other;
  other.setEffect(effectV);

  const auto primaryBefore = primary.serialize();
  const auto primaryAfter = primary.serialize();
  const auto mixed = componentFieldDelta::mixedTopLevelKeys({ primaryBefore, other.serialize() });

  ASSERT_TRUE(componentFieldDelta::changedTopLevelKeys(primaryBefore, primaryAfter).empty());

  const auto keys = componentFieldDelta::withLinkedKeys(componentFieldDelta::reassertedMixedKeys(mixed),
                                                        primaryAfter);
  other.loadFromJSON(componentFieldDelta::applyKeyDelta(other.serialize(), primaryBefore, primaryAfter, keys));

  EXPECT_TRUE(other.getEffect().is_nil());
}
