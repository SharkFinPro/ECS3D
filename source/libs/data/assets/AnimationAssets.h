#ifndef ANIMATIONASSETS_H
#define ANIMATIONASSETS_H

#include "../animation/AnimationClip.h"
#include "../animation/Ragdoll.h"
#include "../animation/Skeleton.h"
#include <uuid.h>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class AssetRegistry;
struct AssetRecord;
enum class AssetType;

// The bodies of Skeleton, AnimationClip and Ragdoll asset records.
struct SkeletonAsset {
  uuids::uuid model;
  Skeleton skeleton;
};

struct AnimationClipAsset {
  uuids::uuid skeleton;
  AnimationClip clip;
};

struct RagdollAsset {
  uuids::uuid skeleton;
  RagdollDefinition ragdoll;
};

// What registering a record parsed; one of them is set.
struct ParsedAnimationAsset {
  std::shared_ptr<const SkeletonAsset> skeleton;
  std::shared_ptr<const AnimationClipAsset> clip;
  std::shared_ptr<const RagdollAsset> ragdoll;
};

// The same for the same model and role, so that importing a model again keeps the references to its records.
[[nodiscard]] uuids::uuid animationAssetId(const uuids::uuid& model, std::string_view role);

// The uuid of the record of the model's clip of that name.
[[nodiscard]] uuids::uuid clipAssetId(const uuids::uuid& model, std::string_view name);

[[nodiscard]] AssetRecord makeSkeletonRecord(const uuids::uuid& model, const Skeleton& skeleton);

[[nodiscard]] AssetRecord makeClipRecord(const uuids::uuid& model, const AnimationClip& clip);

// For the model's own skeleton, which is the one that holds the ragdoll of every model sharing it.
[[nodiscard]] AssetRecord makeRagdollRecord(const uuids::uuid& model, const RagdollDefinition& definition);

// A separate clip was not imported from its skeleton's own model file, so importing that file again keeps it.
void markSeparateClip(AssetRecord& record);

[[nodiscard]] bool isSeparateClip(const AssetRecord& record);

// What to show for a record without a display name; path is its registry key.
[[nodiscard]] std::string animationAssetLabel(AssetType type, const std::string& path);

// Why a Skeleton, AnimationClip or Ragdoll record is unusable. A clip and a ragdoll need their skeleton in the
// registry. A sound record's parsed body is put in parsed, when given.
[[nodiscard]] std::optional<std::string> animationRecordProblem(const AssetRegistry& registry,
                                                                const AssetRecord& record,
                                                                ParsedAnimationAsset* parsed = nullptr);

[[nodiscard]] std::optional<uuids::uuid> skeletonForModel(const AssetRegistry& registry, const uuids::uuid& model);

// Sorted by clip name.
[[nodiscard]] std::vector<uuids::uuid> clipsForSkeleton(const AssetRegistry& registry, const uuids::uuid& skeleton);

// The skeleton's clip of this name. There is at most one, since a clip's uuid is derived from its name.
[[nodiscard]] std::optional<uuids::uuid> clipNamed(const AssetRegistry& registry, const uuids::uuid& skeleton,
                                                   std::string_view name);

[[nodiscard]] std::optional<uuids::uuid> ragdollForSkeleton(const AssetRegistry& registry,
                                                           const uuids::uuid& skeleton);

// What is removed along with an asset, before it and in this order: a skeleton's clips and ragdoll, and each skeleton
// of a model that no other model uses, after those.
[[nodiscard]] std::vector<uuids::uuid> assetsRemovedWith(const AssetRegistry& registry, const uuids::uuid& asset);

#endif //ANIMATIONASSETS_H
