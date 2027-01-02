#ifndef ANIMATIONASSETS_H
#define ANIMATIONASSETS_H

#include "../animation/AnimationClip.h"
#include "../animation/BlendSpace.h"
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

// The bodies of Skeleton, AnimationClip, Ragdoll and BlendSpace asset records.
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
  std::shared_ptr<const BlendSpace> blendSpace;
};

// The same for the same model and role, so that importing a model again keeps the references to its records.
[[nodiscard]] uuids::uuid animationAssetId(const uuids::uuid& model, std::string_view role);

[[nodiscard]] AssetRecord makeSkeletonRecord(const uuids::uuid& model, const Skeleton& skeleton);

[[nodiscard]] AssetRecord makeClipRecord(const uuids::uuid& model, const AnimationClip& clip);

// For the model's own skeleton, which is the one that holds the ragdoll of every model sharing it.
[[nodiscard]] AssetRecord makeRagdollRecord(const uuids::uuid& model, const RagdollDefinition& definition);

// The uuid is a new one and the name is the record's key, so neither follows from a model.
[[nodiscard]] AssetRecord makeBlendSpaceRecord(const uuids::uuid& uuid, const std::string& name,
                                               const BlendSpace& space);

// A separate clip was not imported from its skeleton's own model file, so importing that file again keeps it.
void markSeparateClip(AssetRecord& record);

[[nodiscard]] bool isSeparateClip(const AssetRecord& record);

// What to show for a record without a display name; path is its registry key.
[[nodiscard]] std::string animationAssetLabel(AssetType type, const std::string& path);

// Why a Skeleton, AnimationClip, Ragdoll or BlendSpace record is unusable. A clip and a ragdoll need their skeleton in
// the registry. A sound record's parsed body is put in parsed, when given.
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

// Sorted by name.
[[nodiscard]] std::vector<uuids::uuid> blendSpacesForSkeleton(const AssetRegistry& registry,
                                                              const uuids::uuid& skeleton);

// The blend space of this name, if it is one of the skeleton's.
[[nodiscard]] std::optional<uuids::uuid> blendSpaceNamed(const AssetRegistry& registry, const uuids::uuid& skeleton,
                                                         std::string_view name);

// What is removed along with an asset, before it and in this order: a skeleton's clips, ragdoll and blend spaces, and
// each skeleton of a model that no other model uses, after those.
[[nodiscard]] std::vector<uuids::uuid> assetsRemovedWith(const AssetRegistry& registry, const uuids::uuid& asset);

#endif //ANIMATIONASSETS_H
