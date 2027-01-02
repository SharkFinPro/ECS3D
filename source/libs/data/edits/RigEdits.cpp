#include "RigEdits.h"
#include "AssetWireType.h"
#include "RecordEdits.h"
#include "Replication.h"
#include "animation/ClipEvents.h"
#include "assets/AnimationAssets.h"
#include "assets/AssetRecordValidation.h"
#include "assets/AssetRegistry.h"
#include <Log.h>
#include <PrintableText.h>
#include <algorithm>
#include <unordered_set>
#include <utility>

namespace edits {

namespace {
  // Where planned clips come from: the skeleton's own model file, the file of a model that shares the skeleton,
  // or a file imported for its clips.
  enum class ClipSource {
    ownModel,
    sharingModel,
    clipFile
  };

  AssetOp addOp(const AssetRecord& record)
  {
    nlohmann::json op = { { "assetType", assetTypeToWireString(record.type) },
                          { "uuid", uuids::to_string(record.uuid) },
                          { "name", record.path },
                          { "body", record.body } };
    if (!record.displayName.empty())
    {
      op["displayName"] = record.displayName;
    }

    return { AssetOp::Kind::add, std::move(op) };
  }

  std::string skeletonDisplayName(const std::string& label)
  {
    // The label can come from a file name that is not UTF-8, which a project save refuses.
    const auto replaced = nlohmann::json(label + " skeleton")
                            .dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
    auto name = nlohmann::json::parse(replaced).get<std::string>();
    if (name.size() > maxAssetNameLength)
    {
      std::size_t cut = maxAssetNameLength;
      while (cut > 0 && (static_cast<unsigned char>(name[cut]) & 0xC0) == 0x80)
      {
        --cut;
      }

      name.resize(cut);
    }

    return name;
  }

  void warnSkippedClip(RigPlan& plan, const std::string& name, const std::string& reason)
  {
    plan.warnings.push_back("Skipped the clip '" + printableText(name) + "': " + reason + ".");
  }

  std::optional<AssetRecord> clipRecord(const uuids::uuid& model, const AnimationClip& clip, RigPlan& plan)
  {
    const auto problem = clip.name.empty() ? std::optional<std::string>("it has no name") : clipProblem(clip);
    if (problem)
    {
      warnSkippedClip(plan, clip.name, *problem);
      return std::nullopt;
    }

    try
    {
      auto record = makeClipRecord(model, clip);
      if (record.path.size() <= maxAssetNameLength)
      {
        return record;
      }

      warnSkippedClip(plan, clip.name, "its name is too long");
    }
    catch (const nlohmann::json::exception&)
    {
      warnSkippedClip(plan, clip.name, "its name or a bone name is not UTF-8");
    }

    return std::nullopt;
  }

  // A file brings no events, so a replaced clip keeps the ones it has.
  std::optional<AssetRecord> replacingRecord(const AssetRegistry& registry, const uuids::uuid& model,
                                             const AnimationClip& clip, RigPlan& plan)
  {
    const auto held = registry.animationClip(clipAssetId(model, clip.name));
    if (!held || held->clip.events.empty())
    {
      return clipRecord(model, clip, plan);
    }

    AnimationClip kept = clip;
    kept.events = eventsWithin(held->clip.events, clip.duration);

    return clipRecord(model, kept, plan);
  }

  // A clip import leaves a replaced clip as marked as it was.
  bool marksSeparate(const ClipSource source, const AssetRecord* held)
  {
    return source == ClipSource::sharingModel ||
           (source == ClipSource::clipFile && (!held || isSeparateClip(*held)));
  }

  void planClip(const AssetRegistry& registry, const uuids::uuid& model, const AnimationClip& clip,
                const ClipSource source, RigPlan& plan)
  {
    auto record = replacingRecord(registry, model, clip, plan);
    if (!record)
    {
      return;
    }

    const auto* held = registry.getByUUID(record->uuid);
    if (held && source == ClipSource::sharingModel)
    {
      return;
    }

    if (marksSeparate(source, held))
    {
      markSeparateClip(*record);
    }

    if (record->body.size() > maxRigBodyBytes)
    {
      warnSkippedClip(plan, clip.name, "it is too large");
    }
    else if (!held || held->body != record->body)
    {
      plan.ops.push_back(addOp(*record));
    }
  }

  void planClips(const AssetRegistry& registry, const uuids::uuid& model, const std::vector<AnimationClip>& clips,
                 const ClipSource source, RigPlan& plan)
  {
    std::unordered_set<std::string> names;
    for (const auto& clip : clips)
    {
      if (names.insert(clip.name).second)
      {
        planClip(registry, model, clip, source, plan);
      }
      else
      {
        warnSkippedClip(plan, clip.name, "the file has another clip of that name");
      }
    }
  }

  void planRemovals(const AssetRegistry& registry, const uuids::uuid& skeleton,
                    const std::vector<AnimationClip>& clips, RigPlan& plan)
  {
    for (const auto& uuid : clipsForSkeleton(registry, skeleton))
    {
      const auto& name = registry.animationClip(uuid)->clip.name;
      if (!isSeparateClip(*registry.getByUUID(uuid)) &&
          std::ranges::find(clips, name, &AnimationClip::name) == clips.end())
      {
        plan.ops.push_back({ AssetOp::Kind::remove, replication::buildRemoveAsset(uuid) });
      }
    }
  }

  void warnSharedSkeleton(const AssetRegistry& registry, const uuids::uuid& skeleton, const uuids::uuid& model,
                          RigPlan& plan)
  {
    const auto others = std::ranges::count_if(registry.getAssets(), [&](const auto& entry) {
      return entry.first != model && entry.second.type == AssetType::Model && entry.second.skeleton == skeleton;
    });
    if (others > 0)
    {
      plan.warnings.push_back("The skeleton changed and is shared by " + std::to_string(others) +
                              " other model(s), which it may no longer fit.");
    }
  }

  bool refuseSkeleton(const std::string& reason, RigPlan& plan)
  {
    plan.warnings.push_back("The skeleton was not imported: " + reason + ".");

    return false;
  }

  // False, with a warning, when the skeleton cannot be planned, and so neither can anything that needs it.
  bool planSkeleton(const AssetRegistry& registry, const RigModel& model, const Skeleton& skeleton, RigPlan& plan)
  {
    AssetRecord record;
    try
    {
      record = makeSkeletonRecord(model.uuid, skeleton);
    }
    catch (const nlohmann::json::exception&)
    {
      return refuseSkeleton("a bone name is not UTF-8", plan);
    }

    if (record.body.size() > maxRigBodyBytes)
    {
      return refuseSkeleton("it is too large", plan);
    }

    const auto* held = registry.getByUUID(record.uuid);
    if (!held)
    {
      record.displayName = skeletonDisplayName(model.label);
      plan.ops.push_back(addOp(record));
    }
    else if (held->body != record.body)
    {
      plan.ops.push_back(addOp(record));
      warnSharedSkeleton(registry, record.uuid, model.uuid, plan);
    }

    return true;
  }

  nlohmann::json addModelJSON(const RigModel& model, const uuids::uuid& skeleton)
  {
    nlohmann::json op = { { "assetType", assetTypeToWireString(AssetType::Model) },
                          { "uuid", uuids::to_string(model.uuid) },
                          { "path", model.path } };
    if (!skeleton.is_nil())
    {
      op["skeleton"] = uuids::to_string(skeleton);
    }

    return op;
  }

  // Why the model could not be given a rig, checked first so that a refused model leaves no skeleton behind.
  std::optional<std::string> modelProblem(const AssetRegistry& registry, const RigModel& model)
  {
    if (const auto* held = registry.getByUUID(model.uuid))
    {
      return held->type == AssetType::Model ? std::nullopt : std::optional<std::string>("its uuid is not a model's");
    }

    if (registry.getByPath(model.path))
    {
      return "another asset has its path";
    }

    return refuseAddedAssetReason(addModelJSON(model, {}));
  }

  void planModel(const AssetRegistry& registry, const RigModel& model, const uuids::uuid& skeleton, RigPlan& plan)
  {
    const auto* held = registry.getByUUID(model.uuid);
    if (!held)
    {
      plan.ops.push_back({ AssetOp::Kind::add, addModelJSON(model, skeleton) });
    }
    else if (held->skeleton != skeleton)
    {
      plan.ops.push_back({ AssetOp::Kind::setSkeleton, replication::buildSetModelSkeleton(model.uuid, skeleton) });
    }
  }

  std::optional<EditCommand> commandFor(const AssetRegistry& registry, const SceneManager& sceneManager,
                                        const AssetOp& op)
  {
    switch (op.kind)
    {
      case AssetOp::Kind::add: return commandForAddAsset(op.op, registry);
      case AssetOp::Kind::remove: return commandForRemoveAsset(op.op, registry, sceneManager);
      default: return commandForSetModelSkeleton(op.op, registry);
    }
  }

  bool apply(AssetRegistry& registry, SceneManager& sceneManager,
             const std::shared_ptr<ComponentRegistry>& componentRegistry, const AssetOp& op)
  {
    switch (op.kind)
    {
      case AssetOp::Kind::add:
        return replication::applyAddAsset(registry, sceneManager, componentRegistry, op.op);
      case AssetOp::Kind::remove: return replication::applyRemoveAsset(registry, sceneManager, op.op);
      default: return replication::applySetModelSkeleton(registry, op.op);
    }
  }

  net::Message pack(const AssetOp& op)
  {
    switch (op.kind)
    {
      case AssetOp::Kind::add: return replication::packAddAsset(op.op);
      case AssetOp::Kind::remove: return replication::packRemoveAsset(op.op);
      default: return replication::packSetModelSkeleton(op.op);
    }
  }
}

RigPlan planRigImport(const AssetRegistry& registry, const RigModel& model, const Skeleton& skeleton,
                      const std::vector<AnimationClip>& clips)
{
  RigPlan plan;
  if (const auto problem = modelProblem(registry, model))
  {
    plan.warnings.push_back("Nothing was imported for the model: " + *problem + ".");
    return plan;
  }

  const auto own = animationAssetId(model.uuid, "skeleton");
  // Nil names no skeleton, which leaves the model with its own.
  const auto shared = model.sharedSkeleton && *model.sharedSkeleton != own ? *model.sharedSkeleton : uuids::uuid{};
  if (!shared.is_nil())
  {
    const auto asset = registry.skeleton(shared);
    if (!asset)
    {
      plan.warnings.emplace_back("Nothing was imported: the shared skeleton is not in the project.");
      return plan;
    }

    planClips(registry, asset->model, clips, ClipSource::sharingModel, plan);
  }
  else
  {
    if (!planSkeleton(registry, model, skeleton, plan))
    {
      return plan;
    }

    planClips(registry, model.uuid, clips, ClipSource::ownModel, plan);
    planRemovals(registry, own, clips, plan);
  }

  planModel(registry, model, shared, plan);

  return plan;
}

RigPlan planClipImport(const AssetRegistry& registry, const uuids::uuid& skeleton,
                       const std::vector<AnimationClip>& clips)
{
  RigPlan plan;
  if (const auto asset = registry.skeleton(skeleton))
  {
    planClips(registry, asset->model, clips, ClipSource::clipFile, plan);
  }
  else
  {
    plan.warnings.emplace_back("Nothing was imported: the skeleton is not in the project.");
  }

  return plan;
}

AppliedAssetOps applyAssetOps(AssetRegistry& registry, SceneManager& sceneManager,
                              const std::shared_ptr<ComponentRegistry>& componentRegistry,
                              const std::vector<AssetOp>& ops)
{
  AppliedAssetOps applied;
  for (const auto& op : ops)
  {
    // Derived first: it reads the state the op is about to change.
    auto command = commandFor(registry, sceneManager, op);
    if (!apply(registry, sceneManager, componentRegistry, op))
    {
      Log::warn(LogCategory::assets, "Stopped applying asset changes: the registry refused one.");
      break;
    }

    applied.messages.push_back(pack(op));
    if (command)
    {
      applied.commands.push_back(std::move(*command));
    }
    else
    {
      applied.recordable = false;
    }
  }

  if (!applied.recordable)
  {
    applied.commands.clear();
  }

  return applied;
}

}
