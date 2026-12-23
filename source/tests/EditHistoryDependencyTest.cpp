#include "EditHistoryFixtures.h"
#include "edits/EditDependencies.h"

#include <nlohmann/json.hpp>
#include <algorithm>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace {
  using namespace editHistoryFixtures;
  using edits::HistoryResult;

  using Objects = std::vector<std::shared_ptr<Object>>;

  // Moves each of count new objects and records it, oldest first, returning the position after each.
  std::vector<std::uint64_t> recordMoves(const Scene& scene, edits::EditHistory& history, Objects& objects,
                                         const int count)
  {
    std::vector<std::uint64_t> positions;

    for (int i = 0; i < count; ++i)
    {
      objects.push_back(addObject(scene, "O" + std::to_string(i)));
      const auto transform = transformOf(objects.back());
      const auto before = transform->serialize();
      transform->setPosition({ 1, 0, 0 });
      history.record(edits::EditCommand::componentEdit(objects.back()->getUUID(), before, transform->serialize()));
      positions.push_back(history.position());
    }

    return positions;
  }

  void undoAndApply(const Scene& scene, edits::EditHistory& history)
  {
    const auto outcome = history.undo(*scene.objectManager);
    ASSERT_TRUE(outcome.ok());

    if (outcome.messagePayload)
    {
      ASSERT_EQ(replication::applyComponentEdit(*scene.objectManager, *outcome.messagePayload),
                replication::ComponentEditResult::applied);
    }
    else
    {
      ASSERT_TRUE(outcome.jsonPayload.has_value());
      ASSERT_EQ(replication::applySceneEdit(*scene.objectManager, *outcome.jsonPayload),
                replication::SceneEditResult::applied);
    }
  }

  void eraseForGood(const Scene& scene, const std::shared_ptr<Object>& object)
  {
    scene.objectManager->removeObject(object);
    scene.objectManager->deleteObjectsMarkedForDeletion();
  }

  void rename(const Scene& scene, edits::EditHistory& history, const std::shared_ptr<Object>& object,
              const std::string& name)
  {
    const auto before = object->getName();
    object->setName(name);
    history.record(edits::EditCommand::renameObject(object->getUUID(), before, name));
  }
}

TEST(EditHistoryDependency, ARefusedStepCostsOnlyItselfAmongIndependentOnes)
{
  for (const bool deleted : { false, true })
  {
    SCOPED_TRACE(deleted);
    auto scene = makeScene();
    edits::EditHistory history;
    Objects objects;
    recordMoves(scene, history, objects, 10);

    if (deleted)
    {
      eraseForGood(scene, objects.back());
    }
    else
    {
      transformOf(objects.back())->setPosition({ 9, 9, 9 });
    }

    const auto outcome = history.undo(*scene.objectManager);
    EXPECT_EQ(outcome.result, deleted ? HistoryResult::targetMissing : HistoryResult::targetChanged);
    EXPECT_EQ(outcome.refusedLabel, "Edit Transform");
    EXPECT_EQ(outcome.droppedDependents, 0u);
    ASSERT_EQ(history.undoDepth(), 9u);

    for (int i = 0; i < 9; ++i)
    {
      ASSERT_NO_FATAL_FAILURE(undoAndApply(scene, history));
    }

    EXPECT_EQ(transformOf(objects.front())->getLocalPosition().x, 0.0f);
  }
}

TEST(EditHistoryDependency, ADeletedAssetOnlyCostsItsOwnStep)
{
  AssetScene scene;
  edits::EditHistory history;
  std::vector<uuids::uuid> assets;

  for (int i = 0; i < 10; ++i)
  {
    const auto uuid = uuids::uuid::from_string("10000000-0000-4000-8000-00000000000" + std::to_string(i)).value();
    scene.assetRegistry.registerAsset({ .uuid = uuid, .type = AssetType::Model,
                                        .path = "m" + std::to_string(i), .displayName = "New" });
    history.record(edits::EditCommand::renameAsset(uuid, "Old", "New"));
    assets.push_back(uuid);
  }

  scene.assetRegistry.removeAsset(assets.back());

  EXPECT_EQ(history.undo(*scene.objectManager, &scene.assetRegistry).result, HistoryResult::targetMissing);
  ASSERT_EQ(history.undoDepth(), 9u);

  for (int i = 0; i < 9; ++i)
  {
    EXPECT_TRUE(history.undo(*scene.objectManager, &scene.assetRegistry).ok());
  }
}

TEST(EditHistoryDependency, AnOlderEditOfTheSameComponentGoesButARenameOfTheObjectStays)
{
  auto scene = makeScene();
  edits::EditHistory history;
  rename(scene, history, scene.object, "Renamed");

  const auto transform = transformOf(scene.object);
  for (const float x : { 1.0f, 2.0f })
  {
    const auto before = transform->serialize();
    transform->setPosition({ x, 0, 0 });
    history.record(edits::EditCommand::componentEdit(scene.object->getUUID(), before, transform->serialize()));
  }

  transform->setPosition({ 9, 9, 9 });

  const auto outcome = history.undo(*scene.objectManager);
  EXPECT_EQ(outcome.result, HistoryResult::targetChanged);
  EXPECT_EQ(outcome.droppedDependents, 1u);
  ASSERT_EQ(history.undoDepth(), 1u);
  ASSERT_NO_FATAL_FAILURE(undoAndApply(scene, history));
  EXPECT_EQ(scene.object->getName(), "Object");
}

TEST(EditHistoryDependency, AnObjectDeletedElsewhereTakesItsCreationAndEditsWithIt)
{
  auto scene = makeScene();
  edits::EditHistory history;
  const auto x = addObject(scene, "X");
  history.record(edits::EditCommand::addObject(x->getUUID(), std::nullopt, "X", 1));
  rename(scene, history, x, "Edited");
  eraseForGood(scene, x);

  const auto outcome = history.undo(*scene.objectManager);
  EXPECT_EQ(outcome.result, HistoryResult::targetMissing);
  EXPECT_EQ(outcome.refusedLabel, "Rename Edited");
  EXPECT_EQ(outcome.droppedDependents, 1u);
  EXPECT_FALSE(history.canUndo());
}

// [add P, add B under P, move A under B]: B's creation depends on the refused move, and P's on B's.
TEST(EditHistoryDependency, DependenceIsFollowedThroughDroppedEntries)
{
  auto scene = makeScene();
  edits::EditHistory history;
  const auto p = addObject(scene, "P");
  const auto b = addChildObject(scene, "B", p);
  const auto a = addChildObject(scene, "A", b);
  rename(scene, history, scene.object, "Unrelated");
  history.record(edits::EditCommand::addObject(p->getUUID(), std::nullopt, "P", 1));
  history.record(edits::EditCommand::addObject(b->getUUID(), p->getUUID(), "B", 0));
  history.record(edits::EditCommand::reparentObject(a->getUUID(), std::nullopt, b->getUUID()));

  const auto pUUID = p->getUUID();
  ASSERT_EQ(replication::applySceneEdit(*scene.objectManager,
              replication::buildReparentObject(a->getUUID(), &pUUID)),
            replication::SceneEditResult::applied);

  const auto outcome = history.undo(*scene.objectManager);
  EXPECT_EQ(outcome.result, HistoryResult::targetChanged);
  EXPECT_EQ(outcome.droppedDependents, 2u);
  ASSERT_EQ(history.undoDepth(), 1u);
  ASSERT_NO_FATAL_FAILURE(undoAndApply(scene, history));
  EXPECT_EQ(scene.object->getName(), "Object");
}

TEST(EditHistoryDependency, ARefusedGroupTakesTheOlderEntriesOfItsObjectsOnly)
{
  auto scene = makeScene();
  edits::EditHistory history;
  const auto a = addObject(scene, "A");
  const auto b = addObject(scene, "B");
  rename(scene, history, a, "A1");
  rename(scene, history, b, "B1");
  rename(scene, history, scene.object, "Unrelated");
  a->setName("A2");
  b->setName("B2");
  history.recordBatch({ edits::EditCommand::renameObject(a->getUUID(), "A1", "A2"),
                        edits::EditCommand::renameObject(b->getUUID(), "B1", "B2") });
  b->setName("Interloper");

  const auto outcome = history.undo(*scene.objectManager);
  EXPECT_EQ(outcome.result, HistoryResult::targetChanged);
  EXPECT_EQ(outcome.refusedLabel, "2 Edits");
  EXPECT_EQ(outcome.droppedDependents, 2u);
  ASSERT_EQ(history.undoDepth(), 1u);
  ASSERT_NO_FATAL_FAILURE(undoAndApply(scene, history));
  EXPECT_EQ(scene.object->getName(), "Object");
}

TEST(EditHistoryDependency, NoStateLeftOnTheUndoStackMatchesAnEarlierSavePoint)
{
  auto scene = makeScene();
  edits::EditHistory history;
  Objects objects;
  const auto base = history.position();
  auto saved = recordMoves(scene, history, objects, 4);
  saved.push_back(base);
  ASSERT_NO_FATAL_FAILURE(undoAndApply(scene, history)); // the newest goes to the redo stack
  transformOf(objects[2])->setPosition({ 9, 9, 9 });

  ASSERT_EQ(history.undo(*scene.objectManager).result, HistoryResult::targetChanged);

  const auto expectUnsaved = [&history, &saved] {
    EXPECT_EQ(std::ranges::find(saved, history.position()), saved.end());
  };
  expectUnsaved();

  // Redo tokens stay through an undo-stack drop.
  const auto redone = history.redo(*scene.objectManager);
  ASSERT_TRUE(redone.ok());
  EXPECT_EQ(history.position(), saved[3]);
  ASSERT_EQ(replication::applyComponentEdit(*scene.objectManager, *redone.messagePayload),
            replication::ComponentEditResult::applied);

  ASSERT_NO_FATAL_FAILURE(undoAndApply(scene, history));
  while (history.canUndo())
  {
    expectUnsaved();
    ASSERT_NO_FATAL_FAILURE(undoAndApply(scene, history));
  }
  expectUnsaved();
}

TEST(EditHistoryDependency, ARefusedRedoRenumbersTheRedoStackAndLeavesThePosition)
{
  auto scene = makeScene();
  edits::EditHistory history;
  Objects objects;
  const auto saved = recordMoves(scene, history, objects, 3);
  for (int i = 0; i < 3; ++i)
  {
    ASSERT_NO_FATAL_FAILURE(undoAndApply(scene, history));
  }
  const auto position = history.position();
  transformOf(objects[0])->setPosition({ 9, 9, 9 });

  ASSERT_EQ(history.redo(*scene.objectManager).result, HistoryResult::targetChanged);
  EXPECT_EQ(history.position(), position);
  ASSERT_EQ(history.redoDepth(), 2u);
  ASSERT_TRUE(history.redo(*scene.objectManager).ok());
  EXPECT_NE(history.position(), saved[1]);
}

TEST(EditHistoryDependency, TargetsOverlapByUuidAndFacet)
{
  auto scene = makeScene();
  const auto object = scene.object->getUUID();
  const auto other = someOtherUUID();
  const auto box = nlohmann::json{ { "type", "Collider" }, { "subType", "Box" } };
  const auto sphere = nlohmann::json{ { "type", "Collider" }, { "subType", "Sphere" } };

  const auto overlaps = [](const edits::EditCommand& first, const edits::EditCommand& second) {
    const auto others = second.targets();
    return std::ranges::any_of(first.targets(), [&others](const edits::EditTarget& own) {
      return std::ranges::any_of(others, [&own](const edits::EditTarget& their) {
        return edits::targetsOverlap(own, their);
      });
    });
  };

  const auto script = [&object](const std::string& className) {
    return edits::EditCommand::addComponent(object, "Script", className);
  };
  const auto moveUnder = [&other](const uuids::uuid& child) {
    return edits::EditCommand::reparentObject(child, std::nullopt, other);
  };

  EXPECT_TRUE(overlaps(edits::EditCommand::removeComponent(object, box),
                       edits::EditCommand::removeComponent(object, sphere)));
  EXPECT_TRUE(overlaps(script("A"), script("A")));
  EXPECT_FALSE(overlaps(script("A"), script("B")));
  EXPECT_FALSE(overlaps(script("A"), edits::EditCommand::renameObject(object, "a", "b")));
  EXPECT_FALSE(overlaps(moveUnder(object), moveUnder(anotherUUID())));
  EXPECT_TRUE(overlaps(moveUnder(object), edits::EditCommand::addObject(other, std::nullopt, "P", 0)));
}
