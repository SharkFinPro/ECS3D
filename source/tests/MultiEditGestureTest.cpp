#include <gtest/gtest.h>

#include "ConvexMeshFixtures.h"
#include "Replication.h"
#include "TestScene.h"
#include "edits/EditCommand.h"
#include "edits/EditHistory.h"
#include <AudioSourceEdits.h>
#include <MixedFields.h>
#include <objects/ComponentFieldDelta.h>
#include <objects/Object.h>
#include <objects/components/AudioSource.h>
#include <objects/components/Camera.h>
#include <objects/components/ParticleEmitter.h>
#include <objects/components/RigidBody.h>
#include <objects/components/Script.h>
#include <objects/components/collisions/ConvexMeshCollider.h>
#include <nlohmann/json.hpp>

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>
#include <uuid.h>

namespace {
  const auto clipU = uuids::uuid::from_string("aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa").value();
  const auto clipV = uuids::uuid::from_string("bbbbbbbb-bbbb-bbbb-bbbb-bbbbbbbbbbbb").value();

  // Drives a gesture over a selection the way the Inspector does, the first component being the primary's.
  class Selection {
  public:
    explicit Selection(std::vector<std::shared_ptr<Component>> components)
      : m_components(std::move(components))
    {
      for (const auto& component : m_components)
      {
        m_starts.push_back(component->serialize());
      }
    }

    // One frame: `widget` edits the primary (or leaves it alone), naming `named`, and the others follow.
    void frame(const std::function<void()>& widget = [] {}, const std::vector<std::string>& named = {},
               const std::vector<std::string>& reverted = {})
    {
      std::vector<nlohmann::json> jsons;
      for (const auto& component : m_components)
      {
        jsons.push_back(component->serialize());
      }

      widget();

      if (!m_gesture)
      {
        m_gesture.emplace(jsons);
      }
      m_gesture->advance(named, m_components.front()->serialize());

      for (const auto& key : reverted)
      {
        m_gesture->revert(key);
      }

      for (std::size_t i = reverted.empty() ? 1 : 0; i < m_components.size(); ++i)
      {
        m_components[i]->loadFromJSON(m_gesture->stateFor(i, m_components[i]->serialize()));
      }
    }

    [[nodiscard]] const nlohmann::json& start(const std::size_t index) const { return m_starts.at(index); }

  private:
    std::vector<std::shared_ptr<Component>> m_components;
    std::vector<nlohmann::json> m_starts;
    std::optional<componentFieldDelta::MultiEditGesture> m_gesture;
  };

  struct Sources {
    std::shared_ptr<AudioSource> primary = std::make_shared<AudioSource>();
    std::shared_ptr<AudioSource> other = std::make_shared<AudioSource>();

    [[nodiscard]] Selection select() const { return Selection({ primary, other }); }
  };

  void setDistances(AudioSource& source, const float minDistance, const float maxDistance)
  {
    source.setMinDistance(minDistance);
    source.setMaxDistance(maxDistance);
  }

  std::shared_ptr<Script> makeMover(const float speed, const float power)
  {
    auto script = std::make_shared<Script>("Mover");
    script->setFields(nlohmann::json::array({
      { { "name", "speed" }, { "type", "float" }, { "value", speed } },
      { { "name", "power" }, { "type", "float" }, { "value", power } }
    }));

    return script;
  }

  void setField(Script& script, const std::size_t index, const float value)
  {
    auto fields = script.getFields();
    fields[index]["value"] = value;
    script.setFields(fields);
  }

  float fieldValue(const Script& script, const std::size_t index)
  {
    return script.getFields()[index].at("value").get<float>();
  }
}

TEST(MultiEditGesture, AMixedValueDraggedBackToItsStartIsStillAppliedToTheOthers)
{
  const Sources sources;
  sources.primary->setClip(clipU);
  sources.other->setClip(clipV);
  sources.other->setVolume(0.5f);
  auto selection = sources.select();

  selection.frame([&] { sources.primary->setVolume(0.25f); }, { "volume" });
  EXPECT_EQ(sources.other->getVolume(), 0.25f);

  selection.frame([&] { sources.primary->setVolume(AudioSource::maxVolume); }, { "volume" });
  EXPECT_EQ(sources.other->getVolume(), AudioSource::maxVolume);
  EXPECT_EQ(sources.other->getClip(), clipV);
}

TEST(MultiEditGesture, AMinDraggedPastTheMaxAndBackKeepsEachMax)
{
  const Sources sources;
  setDistances(*sources.primary, 5.0f, 10.0f);
  setDistances(*sources.other, 5.0f, 12.0f);
  auto selection = sources.select();

  selection.frame([&] { sources.primary->setMinDistance(20.0f); });
  EXPECT_EQ(sources.other->getMaxDistance(), 20.0f);

  selection.frame([&] { sources.primary->setMinDistance(6.0f); });
  EXPECT_EQ(sources.other->getMinDistance(), 6.0f);
  EXPECT_EQ(sources.other->getMaxDistance(), 12.0f);
  EXPECT_EQ(sources.primary->getMaxDistance(), 10.0f);
}

TEST(MultiEditGesture, ANearPlaneDraggedPastTheFarOneAndBackKeepsEachFarPlane)
{
  const auto primary = std::make_shared<Camera>();
  const auto other = std::make_shared<Camera>();
  other->setFarPlane(10.0f);
  const float nearPlane = primary->getNearPlane();
  Selection selection({ primary, other });

  selection.frame([&] { primary->setNearPlane(50.0f); });
  EXPECT_GT(other->getFarPlane(), 50.0f);

  selection.frame([&] { primary->setNearPlane(nearPlane); });
  EXPECT_EQ(other->getNearPlane(), nearPlane);
  EXPECT_EQ(other->getFarPlane(), 10.0f);
}

TEST(MultiEditGesture, AMaxTypedAfterTheMinReachesTheOthers)
{
  const Sources sources;
  setDistances(*sources.other, 7.0f, 900.0f);
  auto selection = sources.select();

  selection.frame([&] { sources.primary->setMinDistance(20.0f); });
  EXPECT_EQ(sources.other->getMaxDistance(), 900.0f);

  selection.frame([&] { sources.primary->setMaxDistance(80.0f); });
  EXPECT_EQ(sources.other->getMinDistance(), 20.0f);
  EXPECT_EQ(sources.other->getMaxDistance(), 80.0f);
}

TEST(MultiEditGesture, AMaxRaisedFromEqualDistancesIsCopiedWithTheMin)
{
  const Sources sources;
  setDistances(*sources.primary, 10.0f, 10.0f);
  auto selection = sources.select();

  selection.frame([&] { sources.primary->setMinDistance(12.0f); });
  selection.frame([&] { sources.primary->setMaxDistance(80.0f); });

  EXPECT_EQ(sources.other->getMaxDistance(), 80.0f);
}

TEST(MultiEditGesture, ANamedValueThePrimaryHoldsStaysAppliedForTheGesture)
{
  const Sources sources;
  sources.primary->setClip(clipU);
  sources.other->setClip(clipV);
  auto selection = sources.select();

  selection.frame([] {}, { "clip" });
  EXPECT_EQ(sources.other->getClip(), clipU);

  selection.frame([&] { sources.primary->setVolume(0.25f); }, { "volume" });
  selection.frame();
  EXPECT_EQ(sources.other->getClip(), clipU);
  EXPECT_EQ(sources.other->getVolume(), 0.25f);
}

TEST(MultiEditGesture, NothingCrossesUntilAFieldIsNamedOrChanges)
{
  const Sources sources;
  sources.primary->setClip(clipU);
  sources.other->setClip(clipV);
  sources.other->setLoop(true);
  auto selection = sources.select();

  selection.frame();
  EXPECT_EQ(sources.other->getClip(), clipV);
  EXPECT_TRUE(sources.other->getLoop());

  selection.frame([] {}, { "loop" });
  EXPECT_FALSE(sources.other->getLoop());
  EXPECT_EQ(sources.other->getClip(), clipV);
}

TEST(MultiEditGesture, AMixedCheckboxThePrimaryAlreadyHasOnAppliesItAndKeepsEachEffect)
{
  for (const std::string key : { "playOnStart", "destroyWhenFinished" })
  {
    const auto primary = std::make_shared<ParticleEmitter>();
    const auto other = std::make_shared<ParticleEmitter>();
    primary->setEffect(clipU);
    other->setEffect(clipV);
    primary->setPlayOnStart(true);
    primary->setDestroyWhenFinished(true);
    other->setPlayOnStart(false);
    other->setDestroyWhenFinished(false);
    Selection selection({ primary, other });

    selection.frame([] {}, { key });

    EXPECT_EQ(other->serialize().at(key), true) << key;
    EXPECT_EQ(other->getEffect(), clipV) << key;
    const auto* untouched = key == "playOnStart" ? "destroyWhenFinished" : "playOnStart";
    EXPECT_EQ(other->serialize().at(untouched), false) << key;
  }
}

TEST(MultiEditGesture, ASpeedDragThatEndsWhereThePrimaryBeganAppliesSpeedOnly)
{
  const auto primary = std::make_shared<ParticleEmitter>();
  const auto other = std::make_shared<ParticleEmitter>();
  primary->setEffect(clipU);
  other->setEffect(clipV);
  other->setSpeed(2.0f);
  const float speed = primary->getSpeed();
  Selection selection({ primary, other });

  selection.frame([] {}, { "speed" });

  EXPECT_EQ(other->getSpeed(), speed);
  EXPECT_EQ(other->getEffect(), clipV);
}

TEST(MultiEditGesture, ANamedScriptFieldCrossesUnchangedAndAlone)
{
  const auto primary = makeMover(1.0f, 5.0f);
  const auto other = makeMover(3.0f, 9.0f);
  Selection selection({ primary, other });

  selection.frame([] {}, { "fields.speed" });

  EXPECT_EQ(fieldValue(*other, 0), 1.0f);
  EXPECT_EQ(fieldValue(*other, 1), 9.0f);
  EXPECT_EQ(fieldValue(*primary, 1), 5.0f);
}

TEST(MultiEditGesture, AScriptFieldDraggedBackToItsStartIsStillAppliedToTheOthers)
{
  const auto primary = makeMover(1.0f, 5.0f);
  const auto other = makeMover(3.0f, 9.0f);
  Selection selection({ primary, other });

  selection.frame([&] { setField(*primary, 0, 2.0f); }, { "fields.speed" });
  selection.frame([&] { setField(*primary, 0, 1.0f); }, { "fields.speed" });

  EXPECT_EQ(fieldValue(*other, 0), 1.0f);
  EXPECT_EQ(fieldValue(*other, 1), 9.0f);
}

TEST(MultiEditGesture, ARevertGivesEveryObjectBackItsOwnValue)
{
  const auto primary = makeMover(1.0f, 5.0f);
  const auto other = makeMover(3.0f, 9.0f);
  Selection selection({ primary, other });

  selection.frame([&] { setField(*primary, 0, 2.0f); }, { "fields.speed" });
  ASSERT_EQ(fieldValue(*other, 0), 2.0f);

  // The text box writes its own idea of the old text into the primary on Escape.
  selection.frame([&] { setField(*primary, 0, 0.0f); }, {}, { "fields.speed" });

  EXPECT_EQ(fieldValue(*primary, 0), 1.0f);
  EXPECT_EQ(fieldValue(*other, 0), 3.0f);
  EXPECT_EQ(fieldValue(*primary, 1), 5.0f);
  EXPECT_EQ(fieldValue(*other, 1), 9.0f);
}

TEST(MultiEditGesture, ANamedMaxEqualToTheMinIsStillCopied)
{
  const Sources sources;
  setDistances(*sources.primary, 5.0f, 100.0f);
  setDistances(*sources.other, 7.0f, 900.0f);
  auto selection = sources.select();

  selection.frame([&] { sources.primary->setMinDistance(20.0f); }, { "minDistance" });
  EXPECT_EQ(sources.other->getMaxDistance(), 900.0f);

  selection.frame([&] { sources.primary->setMaxDistance(20.0f); }, { "maxDistance" });
  EXPECT_EQ(sources.other->getMaxDistance(), 20.0f);
}

TEST(MixedFields, NamesAWidgetsFieldOnlyWhenItWasUsed)
{
  const MixedFields mixed({ "loop" });

  EXPECT_FALSE(mixed.edited("volume", false));
  EXPECT_TRUE(mixed.edited("pitch"));
  EXPECT_EQ(mixed.named(), std::vector<std::string>{ "pitch" });
}

TEST(MixedFields, APickOfThePrimarysOwnValueCountsOnlyWhenMixed)
{
  const MixedFields mixed({ "loop" });

  EXPECT_FALSE(mixed.picked("group", false));
  EXPECT_TRUE(mixed.picked("group", true));
  EXPECT_TRUE(mixed.picked("loop", false));
  EXPECT_EQ(mixed.named(), (std::vector<std::string>{ "group", "loop" }));
}

TEST(MultiEditGesture, AFieldThatChangesUnderTheDragIsNotRolledBack)
{
  const Sources sources;
  auto selection = sources.select();

  selection.frame([&] { sources.primary->setVolume(0.5f); });
  sources.other->setPitch(2.0f);
  selection.frame([&] { sources.primary->setVolume(0.25f); });

  EXPECT_EQ(sources.other->getPitch(), 2.0f);
  EXPECT_EQ(sources.other->getVolume(), 0.25f);
}

TEST(MultiEditGesture, AScriptFieldReturnedToItsStartReturnsOnTheOthersToo)
{
  const auto primary = makeMover(1.0f, 5.0f);
  const auto other = makeMover(3.0f, 9.0f);
  Selection selection({ primary, other });

  selection.frame([&] { setField(*primary, 0, 2.0f); });
  EXPECT_EQ(fieldValue(*other, 0), 2.0f);
  setField(*other, 1, 11.0f);

  selection.frame([&] { setField(*primary, 0, 1.0f); });
  EXPECT_EQ(fieldValue(*other, 0), 3.0f);
  EXPECT_EQ(fieldValue(*other, 1), 11.0f);
}

TEST(MultiEditGesture, AHullPutBackReturnsTheOthersOwnHull)
{
  const auto primary = std::make_shared<ConvexMeshCollider>();
  const auto other = std::make_shared<ConvexMeshCollider>();
  ASSERT_TRUE(other->setHull(convexFixtures::tetrahedron()));
  const ConvexHull cube = primary->getHull();
  const ConvexHull tetrahedron = other->getHull();
  Selection selection({ primary, other });

  ConvexHull doubled = cube;
  for (auto& vertex : doubled.vertices)
  {
    vertex *= 2.0f;
  }

  selection.frame([&] { ASSERT_TRUE(primary->setHull(doubled)); });
  EXPECT_EQ(other->getHull().vertices, doubled.vertices);

  selection.frame([&] { ASSERT_TRUE(primary->setHull(cube)); });
  EXPECT_EQ(other->getHull().vertices, tetrahedron.vertices);
  EXPECT_EQ(other->getHull().indices, tetrahedron.indices);
}

TEST(MultiEditGesture, UndoRestoresEveryObjectAndRedoRepeatsTheGesture)
{
  const auto scene = fixtures::makeScene();
  const std::vector<std::shared_ptr<Object>> objects{ fixtures::addObject(scene, "A"),
                                                      fixtures::addObject(scene, "B") };
  const Sources sources;
  setDistances(*sources.other, 7.0f, 900.0f);
  sources.other->setVolume(0.5f);
  objects[0]->addComponent(sources.primary);
  objects[1]->addComponent(sources.other);
  auto selection = sources.select();

  selection.frame([&] { sources.primary->setVolume(0.25f); }, { "volume" });
  selection.frame([&] { sources.primary->setVolume(AudioSource::maxVolume); }, { "volume" });
  selection.frame([&] { sources.primary->setMinDistance(20.0f); }, { "minDistance" });

  const std::vector<std::shared_ptr<AudioSource>> components{ sources.primary, sources.other };
  std::vector<edits::EditCommand> commands;
  for (std::size_t i = 0; i < objects.size(); ++i)
  {
    commands.push_back(edits::EditCommand::componentEdit(objects[i]->getUUID(), selection.start(i),
                                                         components[i]->serialize()));
  }
  EXPECT_EQ(sources.other->getVolume(), AudioSource::maxVolume);

  for (std::size_t i = 0; i < objects.size(); ++i)
  {
    edits::EditHistory history;
    history.record(commands[i]);

    const auto undone = history.undo(*scene.objectManager);
    ASSERT_TRUE(undone.ok());
    ASSERT_EQ(replication::applyComponentEdit(*scene.objectManager, *undone.messagePayload),
              replication::ComponentEditResult::applied);
    EXPECT_EQ(components[i]->serialize(), selection.start(i));

    const auto redone = history.redo(*scene.objectManager);
    ASSERT_TRUE(redone.ok());
    ASSERT_EQ(replication::applyComponentEdit(*scene.objectManager, *redone.messagePayload),
              replication::ComponentEditResult::applied);
    EXPECT_EQ(components[i]->getMinDistance(), 20.0f);
  }

  EXPECT_EQ(sources.other->getVolume(), AudioSource::maxVolume);
  EXPECT_EQ(sources.other->getMaxDistance(), 900.0f);
}

TEST(AudioSourceInspector, AMixedGroupPreviewsAsADash)
{
  EXPECT_STREQ(audioSourceEdits::groupPreview(AudioGroup::voice, true), "-");
  EXPECT_STREQ(audioSourceEdits::groupPreview(AudioGroup::voice, false), "Voice");
  EXPECT_STREQ(audioSourceEdits::groupPreview(AudioGroup::ambience, false), "Ambience");
}

TEST(MultiEditGesture, OneLockCheckboxLeavesEveryObjectsOtherAxes)
{
  const auto primary = std::make_shared<RigidBody>();
  const auto other = std::make_shared<RigidBody>();
  primary->setLockedMovement(axisLock::x);
  other->setLockedMovement(axisLock::y);

  const auto mixed = componentFieldDelta::mixedTopLevelKeys({ primary->serialize(), other->serialize() });
  EXPECT_EQ(mixed, (std::vector<std::string>{ "lockedMovement.0", "lockedMovement.1" }));

  Selection selection({ primary, other });
  selection.frame([&] { primary->setLockedMovement(axisLock::x | axisLock::z); }, { "lockedMovement.2" });
  EXPECT_EQ(other->getLockedMovement(), axisLock::y | axisLock::z);

  // A mixed box the primary already has checked: named, though the primary does not move.
  selection.frame([] {}, { "lockedMovement.0" });
  EXPECT_EQ(primary->getLockedMovement(), axisLock::x | axisLock::z);
  EXPECT_EQ(other->getLockedMovement(), axisLock::x | axisLock::y | axisLock::z);
}
