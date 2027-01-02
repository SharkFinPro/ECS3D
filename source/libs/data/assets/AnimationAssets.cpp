#include "AnimationAssets.h"
#include "AssetRecordValidation.h"
#include "AssetRegistry.h"
#include "../animation/AnimationCodec.h"
#include "../animation/BlendSpaceCodec.h"
#include "../animation/RagdollCodec.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cstddef>
#include <initializer_list>
#include <utility>

namespace {
  using json = nlohmann::json;

  constexpr std::string_view skeletonRole = "skeleton";
  constexpr std::string_view ragdollRole = "ragdoll";
  constexpr const char* separateKey = "separate";
  constexpr std::size_t uuidLength = 36;
  constexpr std::size_t shownUuidLength = 8;

  std::string clipRole(const std::string& name)
  {
    return "clip:" + name;
  }

  // A key is "<owner>/<leaf>". A clip name may hold '/', so the owner's fixed length splits it, not a slash.
  std::string assetKey(const uuids::uuid& owner, const std::string_view leaf)
  {
    return uuids::to_string(owner) + "/" + std::string(leaf);
  }

  // Nothing when the key is absent or does not hold a uuid that is not nil.
  std::optional<uuids::uuid> ownerOf(const json& body, const char* key)
  {
    if (!body.is_object() || !body.contains(key) || !body.at(key).is_string())
    {
      return std::nullopt;
    }

    const auto uuid = uuids::uuid::from_string(body.at(key).get<std::string>());

    return uuid && !uuid->is_nil() ? uuid : std::nullopt;
  }

  std::optional<std::string> identityProblem(const AssetRecord& record, const uuids::uuid& uuid,
                                             const std::string& key)
  {
    if (record.uuid != uuid)
    {
      return "its uuid is not the one derived from its model";
    }

    if (record.path != key)
    {
      return "its name is not the key of its body";
    }

    // An addAsset with a longer one is refused, so the record could be saved but not sent or restored by an undo.
    if (key.size() > maxAssetNameLength)
    {
      return "its name is longer than " + std::to_string(maxAssetNameLength) + " bytes";
    }

    return std::nullopt;
  }

  std::optional<std::string> skeletonProblem(const AssetRecord& record, const json& body, ParsedAnimationAsset& parsed)
  {
    std::string problem;
    auto skeleton = skeletonFromJSON(body, &problem);
    if (!skeleton)
    {
      return problem;
    }

    const auto model = ownerOf(body, "model");
    if (!model)
    {
      return "its body names no model";
    }

    if (auto wrong = identityProblem(record, animationAssetId(*model, skeletonRole),
                                     assetKey(*model, skeletonRole)))
    {
      return wrong;
    }

    parsed.skeleton = std::make_shared<const SkeletonAsset>(SkeletonAsset{ *model, std::move(*skeleton) });

    return std::nullopt;
  }

  std::optional<std::string> clipRecordProblem(const AssetRegistry& registry, const AssetRecord& record,
                                               const json& body, ParsedAnimationAsset& parsed)
  {
    std::string problem;
    auto clip = clipFromJSON(body, &problem);
    if (!clip)
    {
      return problem;
    }

    const auto skeletonId = ownerOf(body, "skeleton");
    if (!skeletonId)
    {
      return "its body names no skeleton";
    }

    if (clip->name.empty())
    {
      return "its clip has no name";
    }

    const auto skeleton = registry.skeleton(*skeletonId);
    if (!skeleton)
    {
      return "there is no skeleton " + uuids::to_string(*skeletonId);
    }

    if (auto wrong = identityProblem(record, animationAssetId(skeleton->model, clipRole(clip->name)),
                                     assetKey(*skeletonId, clip->name)))
    {
      return wrong;
    }

    parsed.clip = std::make_shared<const AnimationClipAsset>(AnimationClipAsset{ *skeletonId, std::move(*clip) });

    return std::nullopt;
  }

  std::optional<std::string> ragdollRecordProblem(const AssetRegistry& registry, const AssetRecord& record,
                                                  const json& body, ParsedAnimationAsset& parsed)
  {
    std::string problem;
    auto ragdoll = ragdollFromJSON(body, &problem);
    if (!ragdoll)
    {
      return problem;
    }

    const auto skeletonId = ownerOf(body, "skeleton");
    if (!skeletonId)
    {
      return "its body names no skeleton";
    }

    const auto skeleton = registry.skeleton(*skeletonId);
    if (!skeleton)
    {
      return "there is no skeleton " + uuids::to_string(*skeletonId);
    }

    // Not keyed under the skeleton, where a clip named "ragdoll" would take the key.
    if (auto wrong = identityProblem(record, animationAssetId(skeleton->model, ragdollRole),
                                     assetKey(skeleton->model, ragdollRole)))
    {
      return wrong;
    }

    parsed.ragdoll = std::make_shared<const RagdollAsset>(RagdollAsset{ *skeletonId, std::move(*ragdoll) });

    return std::nullopt;
  }

  // No skeleton or clip has to be registered: importing a model again can remove a clip, and that must not drop
  // authored work on the next save.
  std::optional<std::string> blendSpaceRecordProblem(const AssetRecord& record, const json& body,
                                                     ParsedAnimationAsset& parsed)
  {
    // An addAsset with a nil uuid is refused, so an undo could not restore the record.
    if (record.uuid.is_nil())
    {
      return "its uuid is nil";
    }

    if (record.path.empty())
    {
      return "it has no name";
    }

    if (record.path.size() > maxAssetNameLength)
    {
      return "its name is longer than " + std::to_string(maxAssetNameLength) + " bytes";
    }

    std::string problem;
    auto space = blendSpaceFromJSON(body, &problem);
    if (!space)
    {
      return problem;
    }

    parsed.blendSpace = std::make_shared<const BlendSpace>(std::move(*space));

    return std::nullopt;
  }

  std::vector<uuids::uuid> uuidsByPath(std::vector<const AssetRecord*> records)
  {
    std::ranges::sort(records, {}, &AssetRecord::path);

    std::vector<uuids::uuid> uuids;
    uuids.reserve(records.size());
    for (const auto* record : records)
    {
      uuids.push_back(record->uuid);
    }

    return uuids;
  }

  bool usedByAnotherModel(const AssetRegistry& registry, const uuids::uuid& skeleton, const uuids::uuid& model)
  {
    return std::ranges::any_of(registry.getAssets(), [&](const auto& entry) {
      return entry.first != model && entry.second.type == AssetType::Model &&
             skeletonForModel(registry, entry.first) == skeleton;
    });
  }

  void addDependents(const AssetRegistry& registry, const uuids::uuid& skeleton, std::vector<uuids::uuid>& removed)
  {
    const auto clips = clipsForSkeleton(registry, skeleton);
    removed.insert(removed.end(), clips.begin(), clips.end());

    if (const auto ragdoll = ragdollForSkeleton(registry, skeleton))
    {
      removed.push_back(*ragdoll);
    }

    const auto spaces = blendSpacesForSkeleton(registry, skeleton);
    removed.insert(removed.end(), spaces.begin(), spaces.end());
  }
}

uuids::uuid animationAssetId(const uuids::uuid& model, const std::string_view role)
{
  return uuids::uuid_name_generator(model)(role);
}

AssetRecord makeSkeletonRecord(const uuids::uuid& model, const Skeleton& skeleton)
{
  json body = skeletonToJSON(skeleton);
  body["model"] = uuids::to_string(model);

  return { .uuid = animationAssetId(model, skeletonRole), .type = AssetType::Skeleton,
           .path = assetKey(model, skeletonRole), .body = body.dump() };
}

AssetRecord makeClipRecord(const uuids::uuid& model, const AnimationClip& clip)
{
  const auto skeleton = animationAssetId(model, skeletonRole);
  json body = clipToJSON(clip);
  body["skeleton"] = uuids::to_string(skeleton);

  return { .uuid = animationAssetId(model, clipRole(clip.name)), .type = AssetType::AnimationClip,
           .path = assetKey(skeleton, clip.name), .body = body.dump() };
}

AssetRecord makeRagdollRecord(const uuids::uuid& model, const RagdollDefinition& definition)
{
  json body = ragdollToJSON(definition);
  body["skeleton"] = uuids::to_string(animationAssetId(model, skeletonRole));

  return { .uuid = animationAssetId(model, ragdollRole), .type = AssetType::Ragdoll,
           .path = assetKey(model, ragdollRole), .body = body.dump() };
}

AssetRecord makeBlendSpaceRecord(const uuids::uuid& uuid, const std::string& name, const BlendSpace& space)
{
  return { .uuid = uuid, .type = AssetType::BlendSpace, .path = name, .body = blendSpaceToJSON(space).dump() };
}

void markSeparateClip(AssetRecord& record)
{
  json body = json::parse(record.body);
  body[separateKey] = true;
  record.body = body.dump();
}

bool isSeparateClip(const AssetRecord& record)
{
  const auto body = json::parse(record.body, nullptr, false);

  return body.is_object() && body.value(separateKey, json(false)) == true;
}

std::string animationAssetLabel(const AssetType type, const std::string& path)
{
  if (type == AssetType::BlendSpace)
  {
    return path;
  }

  if (type == AssetType::Skeleton)
  {
    return "Skeleton " + path.substr(0, shownUuidLength);
  }

  if (type == AssetType::Ragdoll)
  {
    return "Ragdoll " + path.substr(0, shownUuidLength);
  }

  return path.size() > uuidLength + 1 ? path.substr(uuidLength + 1) : path;
}

std::optional<std::string> animationRecordProblem(const AssetRegistry& registry, const AssetRecord& record,
                                                  ParsedAnimationAsset* parsed)
{
  const auto body = json::parse(record.body, nullptr, false);
  if (body.is_discarded())
  {
    return "its body does not parse";
  }

  ParsedAnimationAsset read;
  std::optional<std::string> problem;
  switch (record.type)
  {
    case AssetType::Skeleton: problem = skeletonProblem(record, body, read); break;
    case AssetType::Ragdoll: problem = ragdollRecordProblem(registry, record, body, read); break;
    case AssetType::BlendSpace: problem = blendSpaceRecordProblem(record, body, read); break;
    default: problem = clipRecordProblem(registry, record, body, read); break;
  }
  if (!problem && parsed)
  {
    *parsed = std::move(read);
  }

  return problem;
}

std::optional<uuids::uuid> skeletonForModel(const AssetRegistry& registry, const uuids::uuid& model)
{
  const auto* record = registry.getByUUIDOfType(model, AssetType::Model);
  const auto uuid = record && !record->skeleton.is_nil() ? record->skeleton : animationAssetId(model, skeletonRole);
  if (!registry.getByUUIDOfType(uuid, AssetType::Skeleton))
  {
    return std::nullopt;
  }

  return uuid;
}

std::vector<uuids::uuid> clipsForSkeleton(const AssetRegistry& registry, const uuids::uuid& skeleton)
{
  const auto prefix = assetKey(skeleton, "");

  std::vector<const AssetRecord*> clips;
  for (const auto& [uuid, record] : registry.getAssets())
  {
    if (record.type == AssetType::AnimationClip && record.path.starts_with(prefix))
    {
      clips.push_back(&record);
    }
  }

  return uuidsByPath(std::move(clips));
}

std::optional<uuids::uuid> clipNamed(const AssetRegistry& registry, const uuids::uuid& skeleton,
                                     const std::string_view name)
{
  const auto rig = registry.skeleton(skeleton);
  if (!rig)
  {
    return std::nullopt;
  }

  const auto uuid = animationAssetId(rig->model, clipRole(std::string(name)));
  const auto clip = registry.animationClip(uuid);

  return clip && clip->skeleton == skeleton ? std::optional(uuid) : std::nullopt;
}

std::optional<uuids::uuid> ragdollForSkeleton(const AssetRegistry& registry, const uuids::uuid& skeleton)
{
  const auto asset = registry.skeleton(skeleton);
  if (!asset)
  {
    return std::nullopt;
  }

  const auto uuid = animationAssetId(asset->model, ragdollRole);
  if (!registry.getByUUIDOfType(uuid, AssetType::Ragdoll))
  {
    return std::nullopt;
  }

  return uuid;
}

std::vector<uuids::uuid> blendSpacesForSkeleton(const AssetRegistry& registry, const uuids::uuid& skeleton)
{
  std::vector<const AssetRecord*> spaces;
  for (const auto& [uuid, record] : registry.getAssets())
  {
    const auto space = registry.blendSpace(uuid);
    if (space && space->skeleton == skeleton)
    {
      spaces.push_back(&record);
    }
  }

  return uuidsByPath(std::move(spaces));
}

std::optional<uuids::uuid> blendSpaceNamed(const AssetRegistry& registry, const uuids::uuid& skeleton,
                                           const std::string_view name)
{
  const auto* record = registry.getByPath(std::string(name));
  if (!record)
  {
    return std::nullopt;
  }

  const auto space = registry.blendSpace(record->uuid);

  return space && space->skeleton == skeleton ? std::optional(record->uuid) : std::nullopt;
}

std::vector<uuids::uuid> assetsRemovedWith(const AssetRegistry& registry, const uuids::uuid& asset)
{
  const auto* record = registry.getByUUID(asset);
  std::vector<uuids::uuid> removed;
  if (record && record->type == AssetType::Skeleton)
  {
    addDependents(registry, asset, removed);
    return removed;
  }

  if (!record || record->type != AssetType::Model)
  {
    return removed;
  }

  for (const auto& skeleton : { record->skeleton, animationAssetId(asset, skeletonRole) })
  {
    if (registry.getByUUIDOfType(skeleton, AssetType::Skeleton) && !usedByAnotherModel(registry, skeleton, asset) &&
        std::ranges::find(removed, skeleton) == removed.end())
    {
      addDependents(registry, skeleton, removed);
      removed.push_back(skeleton);
    }
  }

  return removed;
}
