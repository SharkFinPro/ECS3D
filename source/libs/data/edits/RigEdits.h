#ifndef RIGEDITS_H
#define RIGEDITS_H

#include "EditCommand.h"
#include "animation/AnimationClip.h"
#include "animation/Skeleton.h"
#include <Protocol.h>
#include <nlohmann/json.hpp>
#include <uuid.h>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class AssetRegistry;
class ComponentRegistry;
class SceneManager;

// The asset changes that bring a model file's skeleton and clips into a project, applied as one undo step.
namespace edits {

// A larger record body is not planned: an edit server drops a connection that sends a message over 64 MiB.
inline constexpr std::size_t maxRigBodyBytes = 16 * 1024 * 1024;

// op is what applyAddAsset, applyRemoveAsset or applySetModelSkeleton takes. An add over an existing name
// replaces that record's body.
struct AssetOp {
  enum class Kind {
    add,
    remove,
    setSkeleton
  };

  Kind kind;
  nlohmann::json op;
};

struct RigPlan {
  std::vector<AssetOp> ops;   // in the order to apply them
  std::vector<std::string> warnings;
};

struct RigModel {
  uuids::uuid uuid;
  std::string path;    // used only for a model with no record yet, which the plan adds
  std::string label;   // names a new skeleton record
  std::optional<uuids::uuid> sharedSkeleton;
};

// What importing a model file with this skeleton and these clips changes; empty when nothing differs. With a shared
// skeleton the model names it and only the clips it lacks are added.
[[nodiscard]] RigPlan planRigImport(const AssetRegistry& registry, const RigModel& model, const Skeleton& skeleton,
                                    const std::vector<AnimationClip>& clips);

// Adds the clips of another file to a skeleton, replacing those of the same name.
[[nodiscard]] RigPlan planClipImport(const AssetRegistry& registry, const uuids::uuid& skeleton,
                                     const std::vector<AnimationClip>& clips);

// What to send and record. commands is empty when recordable is false.
struct AppliedAssetOps {
  std::vector<net::Message> messages;
  std::vector<EditCommand> commands;
  bool recordable = true;
};

// Applies the ops in turn, stopping at the first the registry refuses.
[[nodiscard]] AppliedAssetOps applyAssetOps(AssetRegistry& registry, SceneManager& sceneManager,
                                            const std::shared_ptr<ComponentRegistry>& componentRegistry,
                                            const std::vector<AssetOp>& ops);

}

#endif //RIGEDITS_H
