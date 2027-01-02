#ifndef ANIMATIONPOSE_H
#define ANIMATIONPOSE_H

#include "AnimationTimeline.h"
#include "AnimationTransition.h"
#include <TransformInterpolator.h>
#include <animation/PoseMath.h>
#include <assets/AnimationAssets.h>
#include <VulkanEngine/components/assets/objects/RigBones.h>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <utility>
#include <vector>

class Animator;
class AssetRegistry;

// A rigged model's bones found in its skeleton by name, since two files that share one may order them differently.
struct RigSkeleton {
  std::shared_ptr<const SkeletonAsset> asset;
  std::vector<int32_t> boneOf;   // per bone of the model, its index in the skeleton, or -1
};

[[nodiscard]] RigSkeleton matchRigSkeleton(std::shared_ptr<const SkeletonAsset> asset,
                                           std::span<const vke::RigBone> bones);

// A clip bound to a skeleton; holds both so that neither address can be another's while it is cached.
struct BoundClip {
  std::shared_ptr<const AnimationClipAsset> clip;
  std::shared_ptr<const SkeletonAsset> skeleton;
  ClipBinding binding;
};

// One binding per clip and skeleton. Any thread.
class ClipBindings {
public:
  // Nothing without both.
  [[nodiscard]] std::shared_ptr<const BoundClip> get(const std::shared_ptr<const AnimationClipAsset>& clip,
                                                     const std::shared_ptr<const SkeletonAsset>& skeleton);
  void clear();

private:
  using Key = std::pair<const AnimationClipAsset*, const SkeletonAsset*>;

  std::mutex m_mutex;
  std::map<Key, std::shared_ptr<const BoundClip>> m_bound;
};

// A clip to show a stopped rig in, without playing it. The phase is clamped to 0..1 and not looped.
struct ClipPreview {
  uuids::uuid clip;
  float phase = 0.0f;
};

struct AnimationFrame {
  bool stopped = true;              // the scene: every rig is at rest
  std::optional<ShownTick> shown;   // nothing while paused or before the first delta: poses hold
  std::optional<ClipPreview> preview = std::nullopt;   // only used while stopped
};

// A preview for one object of a scene.
struct AnimatorPreviewPose {
  uuids::uuid object;
  ClipPreview clip;
};

// The frame `owner`'s rig is posed with.
[[nodiscard]] inline AnimationFrame frameFor(AnimationFrame frame, const std::optional<AnimatorPreviewPose>& preview,
                                             const uuids::uuid& owner)
{
  if (preview && preview->object == owner)
  {
    frame.preview = preview->clip;
  }

  return frame;
}

// What one object plays and the pose it is in. Kept while its model is swapped for another one.
class RigPlayback {
public:
  // animator may be null. Different objects may be updated at once.
  void update(const AnimationFrame& frame, Animator* animator, const AssetRegistry& assets, ClipBindings& bindings,
              const RigSkeleton& skeleton, std::span<const vke::RigBone> bones);

  // In model space, one transform per bone of the model. Empty before the first update.
  [[nodiscard]] std::span<const vke::BoneTransform> pose() const;

private:
  // All of a model's bone that the pose depends on.
  struct ModelBone {
    int32_t skeletonBone = -1;
    int32_t parent = -1;
    vke::BoneTransform rest;

    bool operator==(const ModelBone&) const = default;
  };

  // A clip at a phase.
  struct Playing {
    std::shared_ptr<const BoundClip> clip;   // null: the rest pose
    float phase = 0.0f;
    bool loop = false;

    bool operator==(const Playing&) const = default;
  };

  // What the skeleton's pose is made from.
  struct Source {
    std::shared_ptr<const SkeletonAsset> skeleton;
    Playing to;
    // While weight is below 1, what fades out: a clip that plays on, or else the kept pose of this number.
    std::optional<Playing> from;
    uint64_t kept = 0;
    float weight = 1.0f;

    bool operator==(const Source&) const = default;
  };

  void follow(const AnimationFrame& frame, Animator& animator, const AssetRegistry& assets, ClipBindings& bindings,
              const std::shared_ptr<const SkeletonAsset>& skeleton);
  void takeOver(const AnimationState& state, bool resumed, float tickSeconds, const AssetRegistry& assets,
                ClipBindings& bindings, const std::shared_ptr<const SkeletonAsset>& skeleton);
  [[nodiscard]] Source playingSource(const ShownTick& tick, const AssetRegistry& assets, ClipBindings& bindings,
                                     const std::shared_ptr<const SkeletonAsset>& skeleton) const;
  [[nodiscard]] Source previewSource(const ClipPreview& preview, const AssetRegistry& assets, ClipBindings& bindings,
                                     const std::shared_ptr<const SkeletonAsset>& skeleton) const;
  // Null for a nil or unknown clip, and without a skeleton.
  [[nodiscard]] std::shared_ptr<const BoundClip> boundClip(const uuids::uuid& clip, const AssetRegistry& assets,
                                                           ClipBindings& bindings,
                                                           const std::shared_ptr<const SkeletonAsset>& skeleton) const;
  [[nodiscard]] Playing playing(const PlayedState& played, const ShownTick& tick, const AssetRegistry& assets,
                                ClipBindings& bindings,
                                const std::shared_ptr<const SkeletonAsset>& skeleton) const;
  // True when these are not the bones the pose was built for.
  [[nodiscard]] bool takeModelBones(const RigSkeleton& skeleton, std::span<const vke::RigBone> bones);
  static void samplePlaying(const Playing& playing, const SkeletonAsset* skeleton, Pose& out);
  void sample(const Source& source);
  void fade(const Source& source);
  void resolve(const Source& source);
  void accept(bool otherBones);

  AnimationTimeline m_timeline;
  AnimationTransition m_transition;
  std::optional<ShownTick> m_held;
  std::optional<Source> m_source;
  std::vector<ModelBone> m_bones;
  Pose m_local;
  Pose m_from;   // the kept pose, or else room to sample the clip that fades out
  std::shared_ptr<const SkeletonAsset> m_fromSkeleton;   // of the kept pose
  uint64_t m_kept = 0;                                   // raised for every kept pose
  std::vector<BoneTransform> m_model;
  std::vector<vke::BoneTransform> m_next;
  std::vector<vke::BoneTransform> m_pose;
};

#endif //ANIMATIONPOSE_H
