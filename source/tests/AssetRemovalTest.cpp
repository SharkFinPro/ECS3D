#include <gtest/gtest.h>

#include "AssetBroadcast.h"
#include "AssetRemovalNote.h"
#include "RecordEditsFixtures.h"
#include "Replication.h"
#include "assets/AnimationAssets.h"
#include "assets/AssetRegistry.h"
#include "edits/EditHistory.h"
#include "edits/RecordEdits.h"
#include "objects/ObjectManager.h"
#include "scenes/SceneManager.h"

#include <Log.h>
#include <Protocol.h>
#include <nlohmann/json.hpp>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
  using namespace recordEditsFixtures;
  using Uuids = std::vector<uuids::uuid>;

  uuids::uuid rock()
  {
    return uuids::uuid::from_string("33333333-3333-4333-8333-333333333333").value();
  }

  uuids::uuid pebble()
  {
    return uuids::uuid::from_string("44444444-4444-4444-8444-444444444444").value();
  }

  AssetRecord rigOf(const uuids::uuid& model)
  {
    return makeSkeletonRecord(model, Skeleton::create({ Bone{ .name = "hip" } }).value());
  }

  AssetRecord clipOf(const uuids::uuid& model, const std::string& name)
  {
    const BoneTrack track{ "hip", {}, { glm::vec3(1.0f) }, {} };

    return makeClipRecord(model, { .name = name, .duration = 1.0f, .tracks = { track } });
  }

  void addModel(AssetRegistry& registry, const uuids::uuid& model, const std::string& path)
  {
    registry.registerAsset({ .uuid = model, .type = AssetType::Model, .path = path });
  }

  // The rock has a skeleton with two clips; the pebble has no rig of its own.
  void addRig(AssetRegistry& registry)
  {
    addModel(registry, rock(), "models/rock.glb");
    addModel(registry, pebble(), "models/pebble.glb");
    registry.registerAsset(rigOf(rock()));
    registry.registerAsset(clipOf(rock(), "walk"));
    registry.registerAsset(clipOf(rock(), "idle"));
  }

  Uuids rockClips()
  {
    return { clipOf(rock(), "idle").uuid, clipOf(rock(), "walk").uuid };
  }

  Uuids rockRig()
  {
    auto rig = rockClips();
    rig.push_back(rigOf(rock()).uuid);

    return rig;
  }

  // What a registry holds, comparable as a whole.
  std::map<std::string, std::string> contents(const AssetRegistry& registry)
  {
    std::map<std::string, std::string> held;
    for (const auto& [uuid, record] : registry.getAssets())
    {
      held[uuidString(uuid)] = record.path + "|" + record.displayName + "|" + record.body + "|" +
                               uuidString(record.skeleton);
    }

    return held;
  }

  // The editor's registry and history, beside the server's registry and another view of it.
  struct Editing {
    AssetScene scene;
    AssetRegistry server;
    AssetRegistry view;
    SceneManager scenes;
    edits::EditHistory history;

    Editing()
    {
      for (auto* registry : { &scene.assetRegistry, &server, &view })
      {
        addRig(*registry);
      }
    }

    // The server applies the message, and both views apply what it broadcasts back.
    void receive(const net::Message& message)
    {
      const auto& components = scene.componentRegistry;
      std::optional<net::Message> broadcast;
      if (message.getType() == net::MessageType::removeAsset)
      {
        const auto op = replication::unpackRemoveAsset(message);
        broadcast = replication::removeAssetBroadcast(server, op);
        EXPECT_TRUE(replication::applyRemoveAsset(server, scenes, op));
      }
      else
      {
        const auto asset = replication::unpackAddAsset(message);
        EXPECT_TRUE(replication::applyAddAsset(server, scenes, components, asset));
        broadcast = replication::addAssetBroadcast(server, scenes, asset);
      }

      ASSERT_TRUE(broadcast.has_value());
      for (auto* registry : { &scene.assetRegistry, &view })
      {
        EXPECT_TRUE(replication::applyAssetBroadcast(*registry, scenes, components, *broadcast, LogCategory::editor));
      }
    }

    void remove(const uuids::uuid& asset)
    {
      auto removal = edits::assetRemoval(asset, scene.assetRegistry, scenes);
      ASSERT_EQ(removal.commands.size(), removal.ops.size());
      for (const auto& op : removal.ops)
      {
        receive(replication::packRemoveAsset(op));
      }

      history.recordBatch(std::move(removal.commands));
    }

    edits::HistoryOutcome step(const bool undo)
    {
      auto outcome = undo ? history.undo(*scene.objectManager, &scene.assetRegistry)
                          : history.redo(*scene.objectManager, &scene.assetRegistry);
      if (outcome.messagePayload)
      {
        receive(*outcome.messagePayload);
      }

      for (const auto& message : outcome.messagePayloads)
      {
        receive(message);
      }

      return outcome;
    }
  };
}

TEST(AssetRemoval, AModelTakesItsSkeletonAndClips)
{
  AssetRegistry registry;
  addRig(registry);

  EXPECT_EQ(assetsRemovedWith(registry, rock()), rockRig());
  EXPECT_TRUE(assetsRemovedWith(registry, pebble()).empty());
  EXPECT_TRUE(assetsRemovedWith(registry, rockClips().front()).empty());
  EXPECT_TRUE(assetsRemovedWith(registry, anotherUUID()).empty());
}

TEST(AssetRemoval, ASkeletonTakesItsClips)
{
  AssetRegistry registry;
  addRig(registry);

  EXPECT_EQ(assetsRemovedWith(registry, rigOf(rock()).uuid), rockClips());
}

TEST(AssetRemoval, ASharedSkeletonStaysUntilItsLastModelGoes)
{
  AssetRegistry registry;
  addRig(registry);
  ASSERT_TRUE(registry.setModelSkeleton(pebble(), rigOf(rock()).uuid));

  EXPECT_TRUE(assetsRemovedWith(registry, rock()).empty());
  EXPECT_TRUE(assetsRemovedWith(registry, pebble()).empty());

  registry.removeAsset(rock());
  EXPECT_EQ(assetsRemovedWith(registry, pebble()), rockRig());
}

TEST(AssetRemoval, AModelTakesBothItsNamedAndItsOwnSkeleton)
{
  AssetRegistry registry;
  addRig(registry);
  registry.registerAsset(rigOf(pebble()));
  ASSERT_TRUE(registry.setModelSkeleton(pebble(), rigOf(rock()).uuid));
  registry.removeAsset(rock());

  auto expected = rockRig();
  expected.push_back(rigOf(pebble()).uuid);
  EXPECT_EQ(assetsRemovedWith(registry, pebble()), expected);

  // Naming its own skeleton lists it once.
  ASSERT_TRUE(registry.setModelSkeleton(pebble(), rigOf(pebble()).uuid));
  EXPECT_EQ(assetsRemovedWith(registry, pebble()), Uuids{ rigOf(pebble()).uuid });
}

TEST(AssetRemoval, TheNoteCountsWhatGoes)
{
  AssetRegistry registry;
  addRig(registry);

  EXPECT_EQ(assetRemovalNote(registry, rock()), "Its skeleton and 2 animation clips are deleted with it.");
  EXPECT_EQ(assetRemovalNote(registry, rigOf(rock()).uuid), "Its 2 animation clips are deleted with it.");
  EXPECT_EQ(assetRemovalNote(registry, pebble()), "");

  registry.removeAsset(clipOf(rock(), "idle").uuid);
  EXPECT_EQ(assetRemovalNote(registry, rigOf(rock()).uuid), "Its 1 animation clip is deleted with it.");

  registry.removeAsset(clipOf(rock(), "walk").uuid);
  EXPECT_EQ(assetRemovalNote(registry, rock()), "Its skeleton is deleted with it.");

  registry.registerAsset(rigOf(pebble()));
  ASSERT_TRUE(registry.setModelSkeleton(pebble(), rigOf(rock()).uuid));
  registry.removeAsset(rock());
  EXPECT_EQ(assetRemovalNote(registry, pebble()), "Its 2 skeletons are deleted with it.");
}

TEST(AssetRemoval, TheAssetItselfIsRemovedLast)
{
  AssetScene scene;
  SceneManager scenes;
  addRig(scene.assetRegistry);

  const auto removal = edits::assetRemoval(rock(), scene.assetRegistry, scenes);
  auto expected = rockRig();
  expected.push_back(rock());

  Uuids removed;
  for (const auto& op : removal.ops)
  {
    removed.push_back(uuids::uuid::from_string(op.at("uuid").get<std::string>()).value());
  }

  EXPECT_EQ(removed, expected);
  EXPECT_EQ(removal.commands.size(), expected.size());
}

TEST(AssetRemoval, AnAssetThatCannotBeRecordedStillHasItsRemoval)
{
  AssetScene scene;
  SceneManager scenes;

  const auto removal = edits::assetRemoval(anotherUUID(), scene.assetRegistry, scenes);
  EXPECT_EQ(removal.ops.size(), 1u);
  EXPECT_TRUE(removal.commands.empty());
}

TEST(AssetRemoval, OneUndoBringsEverythingBackAndOneRedoRemovesIt)
{
  Editing editing;
  const auto start = contents(editing.server);

  editing.remove(rock());
  const auto removed = contents(editing.server);
  ASSERT_EQ(removed.size(), 1u);
  EXPECT_EQ(editing.history.undoDepth(), 1u);
  EXPECT_EQ(editing.history.nextUndoLabel(*editing.scene.objectManager, &editing.scene.assetRegistry),
            "Delete Asset rock.glb");

  const auto undone = editing.step(true);
  EXPECT_EQ(undone.result, edits::HistoryResult::applied);
  EXPECT_EQ(undone.messagePayloads.size(), 4u);
  EXPECT_EQ(contents(editing.server), start);
  EXPECT_EQ(contents(editing.view), start);
  EXPECT_EQ(editing.history.nextRedoLabel(*editing.scene.objectManager, &editing.scene.assetRegistry),
            "Delete Asset rock.glb");

  EXPECT_EQ(editing.step(false).result, edits::HistoryResult::applied);
  EXPECT_EQ(contents(editing.server), removed);
  EXPECT_EQ(contents(editing.view), removed);

  EXPECT_EQ(editing.step(true).result, edits::HistoryResult::applied);
  EXPECT_EQ(contents(editing.view), start);
}

TEST(AssetRemoval, AnAssetThatCameBackRefusesTheWholeUndo)
{
  Editing editing;
  editing.remove(rock());
  editing.scene.assetRegistry.registerAsset(rigOf(rock()));

  const auto outcome = editing.history.undo(*editing.scene.objectManager, &editing.scene.assetRegistry);
  EXPECT_EQ(outcome.result, edits::HistoryResult::targetChanged);
  EXPECT_EQ(outcome.conflict, rigOf(rock()).uuid);
  EXPECT_TRUE(outcome.messagePayloads.empty());
  EXPECT_FALSE(outcome.messagePayload.has_value());
}

TEST(AssetRemoval, AGroupMayNotMixAssetAndOtherCommands)
{
  AssetScene scene;
  SceneManager scenes;
  addRig(scene.assetRegistry);
  auto removal = edits::assetRemoval(rock(), scene.assetRegistry, scenes);
  edits::EditHistory history;

  auto mixed = removal.commands;
  mixed.push_back(edits::EditCommand::renameAsset(pebble(), "", "Stone"));
  EXPECT_THROW(history.recordBatch(std::move(mixed)), std::invalid_argument);
  EXPECT_FALSE(history.canUndo());

  history.recordBatch(std::move(removal.commands));
  EXPECT_TRUE(history.canUndo());
}
