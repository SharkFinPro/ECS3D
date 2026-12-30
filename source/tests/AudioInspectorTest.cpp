#include <gtest/gtest.h>

#include "TestScene.h"
#include "Replication.h"
#include "edits/EditCommand.h"
#include "edits/EditHistory.h"
#include <AddComponentOffer.h>
#include <AssetDragDrop.h>
#include <AssetReferences.h>
#include <AudioSourceEdits.h>
#include <ComponentRegistry.h>
#include <assets/AssetRegistry.h>
#include <objects/ComponentFieldDelta.h>
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <objects/components/AudioListener.h>
#include <objects/components/AudioSource.h>
#include <scenes/SceneManager.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <functional>
#include <memory>
#include <string>
#include <uuid.h>

namespace {
  using audioSourceEdits::change;

  uuids::uuid uuidFrom(const std::string& text)
  {
    return uuids::uuid::from_string(text).value();
  }

  const auto clipU = uuidFrom("aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa");
  const auto clipV = uuidFrom("bbbbbbbb-bbbb-bbbb-bbbb-bbbbbbbbbbbb");

  // Records the edit as the Inspector does, then undoes and redoes it against the live object.
  template <typename Component>
  void expectUndoable(const std::function<bool(Component&)>& edit)
  {
    const auto scene = fixtures::makeScene();
    const auto object = fixtures::addObject(scene, "Speaker");
    const auto component = std::make_shared<Component>();
    object->addComponent(component);

    const auto before = component->serialize();
    ASSERT_TRUE(edit(*component));
    const auto after = component->serialize();
    ASSERT_NE(before, after);

    edits::EditHistory history;
    history.record(edits::EditCommand::componentEdit(object->getUUID(), before, after));

    const auto undone = history.undo(*scene.objectManager);
    ASSERT_TRUE(undone.ok());
    ASSERT_EQ(replication::applyComponentEdit(*scene.objectManager, *undone.messagePayload),
              replication::ComponentEditResult::applied);
    EXPECT_EQ(component->serialize(), before);

    const auto redone = history.redo(*scene.objectManager);
    ASSERT_TRUE(redone.ok());
    ASSERT_EQ(replication::applyComponentEdit(*scene.objectManager, *redone.messagePayload),
              replication::ComponentEditResult::applied);
    EXPECT_EQ(component->serialize(), after);
  }

  // What the Inspector does to another selected object once the primary has been edited.
  void propagate(const nlohmann::json& primaryBefore, AudioSource& primary, AudioSource& other,
                 const std::string& named)
  {
    const auto primaryAfter = primary.serialize();
    const auto keys = componentFieldDelta::propagatedKeys({ named }, primaryBefore, primaryAfter);

    other.loadFromJSON(componentFieldDelta::applyKeyDelta(other.serialize(), primaryBefore, primaryAfter, keys));
  }

  void setDistances(AudioSource& source, const float minDistance, const float maxDistance)
  {
    source.setMinDistance(minDistance);
    source.setMaxDistance(maxDistance);
  }
}

TEST(AudioComponentOffer, EachIsOfferedUntilTheObjectHasOne)
{
  const auto scene = fixtures::makeScene();

  for (const auto type : { ComponentType::audioSource, ComponentType::audioListener })
  {
    const auto object = fixtures::addObject(scene, "Speaker");
    const auto entry = std::ranges::find(addComponentOffer::entries, type, &addComponentOffer::Entry::checkType);
    ASSERT_NE(entry, addComponentOffer::entries.end());
    EXPECT_TRUE(addComponentOffer::isOffered(*object, *entry));

    const auto created = scene.componentRegistry->create(entry->key);
    ASSERT_NE(created, nullptr);
    EXPECT_EQ(created->getType(), type);

    object->addComponent(created);
    EXPECT_FALSE(addComponentOffer::isOffered(*object, *entry));
  }
}

TEST(AudioSourceInspector, EveryFieldEditUndoesAndRedoes)
{
  const std::function<bool(AudioSource&)> fieldEdits[] = {
    [](AudioSource& s) { return change(s, &AudioSource::getClip, &AudioSource::setClip, clipU); },
    [](AudioSource& s) { return change(s, &AudioSource::getGroup, &AudioSource::setGroup, AudioGroup::voice); },
    [](AudioSource& s) { return change(s, &AudioSource::getPlayOnStart, &AudioSource::setPlayOnStart, false); },
    [](AudioSource& s) { return change(s, &AudioSource::getLoop, &AudioSource::setLoop, true); },
    [](AudioSource& s) { return change(s, &AudioSource::getVolume, &AudioSource::setVolume, 0.25f); },
    [](AudioSource& s) { return change(s, &AudioSource::getPitch, &AudioSource::setPitch, 2.0f); },
    [](AudioSource& s) { return change(s, &AudioSource::getSpatial, &AudioSource::setSpatial, false); },
    [](AudioSource& s) { return change(s, &AudioSource::getMinDistance, &AudioSource::setMinDistance, 20.0f); },
    [](AudioSource& s) { return audioSourceEdits::changeMaxDistance(s, 400.0f); }
  };

  for (const auto& edit : fieldEdits)
  {
    expectUndoable<AudioSource>(edit);
  }
}

TEST(AudioListenerInspector, ActiveEditUndoesAndRedoes)
{
  expectUndoable<AudioListener>([](AudioListener& listener) {
    listener.setActive(false);
    return true;
  });
}

TEST(AudioSourceInspector, AWidgetThatLeavesTheValueAloneIsNotAnEdit)
{
  AudioSource source;

  EXPECT_FALSE(change(source, &AudioSource::getVolume, &AudioSource::setVolume, AudioSource::maxVolume + 1.0f));
  EXPECT_FALSE(change(source, &AudioSource::getLoop, &AudioSource::setLoop, false));
  EXPECT_TRUE(change(source, &AudioSource::getLoop, &AudioSource::setLoop, true));
}

TEST(AudioSourceInspector, AMaxBelowTheMinIsStoredAsTheMin)
{
  AudioSource source;
  setDistances(source, 20.0f, 100.0f);

  EXPECT_TRUE(audioSourceEdits::changeMaxDistance(source, 8.0f));
  source.setMinDistance(5.0f);
  EXPECT_EQ(source.getMaxDistance(), 20.0f);
}

TEST(AudioSourceInspector, DistancesShowForASpatialOrMixedSource)
{
  AudioSource source;
  EXPECT_TRUE(audioSourceEdits::showsDistances(source, false));

  source.setSpatial(false);
  EXPECT_FALSE(audioSourceEdits::showsDistances(source, false));
  EXPECT_TRUE(audioSourceEdits::showsDistances(source, true));
}

TEST(AudioSourceInspector, TheClipSlotTakesOnlySounds)
{
  AssetRegistry registry;
  AssetRecord sound;
  sound.uuid = clipU;
  sound.type = AssetType::Audio;
  sound.path = "assets/audio/beep.wav";
  registry.registerAsset(sound);
  AssetRecord texture;
  texture.uuid = clipV;
  texture.type = AssetType::Texture;
  texture.path = "assets/textures/brick.png";
  registry.registerAsset(texture);

  EXPECT_STREQ(assetDragDrop::payloadId(AssetType::Audio), assetDragDrop::audio);
  EXPECT_STRNE(assetDragDrop::payloadId(AssetType::Texture), assetDragDrop::audio);
  EXPECT_NE(assetDragDrop::slotRecord(registry, assetDragDrop::audio, clipU), nullptr);
  EXPECT_EQ(assetDragDrop::slotRecord(registry, assetDragDrop::audio, clipV), nullptr);
}

TEST(AudioSourceInspector, AClipCountsAsAReferenceToTheSound)
{
  const auto scene = fixtures::makeScene();
  const auto source = std::make_shared<AudioSource>();
  source->setClip(clipU);
  const auto object = fixtures::addObject(scene, "Speaker");
  object->addComponent(source);

  SceneManager sceneManager;
  AssetRegistry registry;
  AssetRecord prefab;
  prefab.uuid = uuidFrom("44444444-4444-4444-4444-444444444444");
  prefab.type = AssetType::Prefab;
  prefab.path = "Prefab";
  prefab.body = object->serialize().dump();
  registry.registerAsset(prefab);

  EXPECT_EQ(countAssetReferences(sceneManager, registry, clipU), 1);
  EXPECT_EQ(countAssetReferences(sceneManager, registry, clipV), 0);
}

TEST(AudioSourceMultiSelect, RaisingTheMinPastTheMaxLeavesTheOthersMax)
{
  AudioSource primary;
  AudioSource wide;
  AudioSource narrow;
  setDistances(primary, 5.0f, 10.0f);
  setDistances(wide, 5.0f, 500.0f);
  setDistances(narrow, 5.0f, 10.0f);
  const auto before = primary.serialize();

  primary.setMinDistance(20.0f);
  propagate(before, primary, wide, "minDistance");
  propagate(before, primary, narrow, "minDistance");

  EXPECT_EQ(wide.getMinDistance(), 20.0f);
  EXPECT_EQ(wide.getMaxDistance(), 500.0f);
  EXPECT_EQ(narrow.getMaxDistance(), 20.0f);
}

TEST(AudioSourceMultiSelect, LoweringTheMinDoesNotCopyARevealedMax)
{
  AudioSource primary;
  AudioSource other;
  setDistances(primary, 20.0f, 10.0f);
  setDistances(other, 30.0f, 500.0f);
  const auto before = primary.serialize();

  primary.setMinDistance(5.0f);
  propagate(before, primary, other, "minDistance");

  EXPECT_EQ(other.getMinDistance(), 5.0f);
  EXPECT_EQ(other.getMaxDistance(), 500.0f);
}

TEST(AudioSourceMultiSelect, AMaxEditStillReachesTheOthers)
{
  AudioSource primary;
  AudioSource other;
  setDistances(other, 7.0f, 500.0f);
  const auto before = primary.serialize();

  EXPECT_TRUE(audioSourceEdits::changeMaxDistance(primary, 80.0f));
  propagate(before, primary, other, "maxDistance");

  EXPECT_EQ(other.getMinDistance(), 7.0f);
  EXPECT_EQ(other.getMaxDistance(), 80.0f);
}

TEST(AudioSourceMultiSelect, DroppingThePrimarysOwnClipAppliesItToTheSelection)
{
  AudioSource primary;
  AudioSource other;
  primary.setClip(clipU);
  other.setClip(clipV);
  other.setGroup(AudioGroup::voice);

  propagate(primary.serialize(), primary, other, "clip");

  EXPECT_EQ(other.getClip(), clipU);
  EXPECT_EQ(other.getGroup(), AudioGroup::voice);
}

TEST(AudioSourceMultiSelect, ClearingANilPrimaryClearsTheOtherObject)
{
  AudioSource primary;
  AudioSource other;
  other.setClip(clipV);

  propagate(primary.serialize(), primary, other, "clip");

  EXPECT_TRUE(other.getClip().is_nil());
}
