#ifndef RECORDEDITS_H
#define RECORDEDITS_H

#include "EditCommand.h"
#include <nlohmann/json_fwd.hpp>
#include <optional>
#include <vector>

class ObjectManager;
class SceneAsset;
class SceneManager;

// Derives the EditCommand for an edit the editor is ABOUT to send, reading the before state from the
// editor's replicated view as it stands before that edit is applied or sent. Headless and side-effect
// free, so a mutation callback records what it sends without learning how a command is shaped.
//
// std::nullopt means nothing faithful can be recorded: an op nothing here handles, a uuid that will not
// parse, a creating op (addObject, duplicateObject, instantiatePrefab, restoreObject) that names no usable
// uuid for what it creates (absent, unparseable or nil), a restoreObject with an "adopt" list or whose body
// repeats a uuid or names one the view already holds, or a target the view does not have (a view a round trip
// behind the authority). The edit itself still goes out - only the history entry is skipped.
namespace edits {

// assetRegistry is only read for instantiatePrefab, to capture the prefab's current body alongside the
// command (see EditCommand::instantiatePrefab) - nullopt when omitted, the same as every other kind's
// derivation reading only the ObjectManager view. The four scene script ops are the exception: they read
// the scene's script list instead, and yield nullopt without a scene, for a class that is absent (or, for an
// add, already present), or for a malformed or no-op edit.
[[nodiscard]] std::optional<EditCommand> commandForSceneEdit(const nlohmann::json& edit,
                                                             const ObjectManager& view,
                                                             const AssetRegistry* assetRegistry = nullptr,
                                                             const SceneAsset* scene = nullptr);

// A "batch" sceneEdit's commands, one per op in order. Since the editor never applies a structural edit
// to its own view (see the module comment), the view stays pre-batch for every op - so this simulates the
// batch on a scratch copy of view as it derives each op's command, the same way EditHistory::undo/redo
// simulate a group's reverse, applying each op to the scratch after deriving its command so the next op's
// derivation sees what it would actually see once the ops before it had landed. nullopt if any op's
// command cannot be derived, or if a dry-run apply of an op (needed to keep the scratch in sync for the
// ops after it) does not return applied - the same "nothing faithful can be recorded" contract as a single
// op. A non-batch edit is passed straight through to commandForSceneEdit (scene included); a scene script
// op inside a batch has no command, since the authority refuses it there.
[[nodiscard]] std::optional<std::vector<EditCommand>> commandsForSceneEdit(const nlohmann::json& edit,
                                                                          const ObjectManager& view,
                                                                          const AssetRegistry* assetRegistry = nullptr,
                                                                          const SceneAsset* scene = nullptr);

// An addAsset over a uuid the registry already holds is a record replacement (a prefab body edit, or
// "Save as Prefab" over an existing name), so it derives a replaceAsset carrying the current record as
// its before state rather than an addAsset. A terrain addAsset is never derived here: its chunks are not in the
// registry, so the create flow records its own command with commandForTerrainAdd.
[[nodiscard]] std::optional<EditCommand> commandForAddAsset(const nlohmann::json& asset,
                                                            const AssetRegistry& view);

[[nodiscard]] std::optional<EditCommand> commandForRenameAsset(const nlohmann::json& op,
                                                               const AssetRegistry& view);

// nullopt when the uuid is no Model's in the view or the skeleton field holds no uuid.
[[nodiscard]] std::optional<EditCommand> commandForSetModelSkeleton(const nlohmann::json& op,
                                                                    const AssetRegistry& view);

// A scene record carries the whole scene (SceneAsset::serialize()) as its body, so undo re-adds it with its
// objects and scripts; nullopt when the SceneManager has no scene under the uuid. A terrain record carries its
// description and chunks from the store, so undo re-adds them. It is not recorded without a store that holds the
// terrain, or while the store's volume has not yet held the description's chunkCount chunks (the terrain has not fully
// arrived, and an undo would bring back a partial one); that refusal is logged at info.
[[nodiscard]] std::optional<EditCommand> commandForRemoveAsset(const nlohmann::json& op,
                                                               const AssetRegistry& view,
                                                               const SceneManager& sceneManager,
                                                               const terrain::TerrainStore* terrains = nullptr);

// What deleting an asset sends and records: one removeAsset for it and for each asset that goes with it
// (assetsRemovedWith), the asset itself last. commands is empty when any of them cannot be recorded.
struct AssetRemoval {
  std::vector<nlohmann::json> ops;
  std::vector<EditCommand> commands;
};

[[nodiscard]] AssetRemoval assetRemoval(const uuids::uuid& asset, const AssetRegistry& view,
                                        const SceneManager& sceneManager,
                                        const terrain::TerrainStore* terrains = nullptr);

}

#endif //RECORDEDITS_H
