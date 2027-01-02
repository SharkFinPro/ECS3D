#ifndef ANIMATIONASSETDETAILS_H
#define ANIMATIONASSETDETAILS_H

#include <animation/AnimationClip.h>
#include <animation/Skeleton.h>
#include <assets/AnimationAssets.h>
#include <assets/AssetRegistry.h>
#include <uuid.h>
#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <optional>
#include <set>
#include <string>
#include <vector>

// What the editor says about skeletons and animation clips.
namespace animationAssetDetails {
  // The model to show a skeleton's clips on: its own if that still uses it, else the first by path that does.
  [[nodiscard]] inline std::optional<uuids::uuid> previewModel(const AssetRegistry& assets,
                                                               const uuids::uuid& skeleton)
  {
    const auto asset = assets.skeleton(skeleton);
    if (!asset)
    {
      return std::nullopt;
    }

    // skeletonForModel also answers for a model that is not registered.
    if (assets.getByUUIDOfType(asset->model, AssetType::Model) && skeletonForModel(assets, asset->model) == skeleton)
    {
      return asset->model;
    }

    const AssetRecord* first = nullptr;
    for (const auto& [uuid, record] : assets.getAssets())
    {
      if (record.type == AssetType::Model && (!first || record.path < first->path) &&
          skeletonForModel(assets, uuid) == skeleton)
      {
        first = &record;
      }
    }

    return first ? std::optional(first->uuid) : std::nullopt;
  }

  // Bones of the skeleton that a track of the clip has a sample for.
  [[nodiscard]] inline std::size_t animatedBoneCount(const Skeleton& skeleton, const AnimationClip& clip)
  {
    std::set<int> bones;

    for (const auto& track : clip.tracks)
    {
      const bool sampled = !track.rotations.empty() || !track.translations.empty() || !track.scales.empty();

      if (const int bone = skeleton.findBone(track.bone); sampled && bone >= 0)
      {
        bones.insert(bone);
      }
    }

    return bones.size();
  }

  struct BoneTree {
    std::vector<std::size_t> roots;
    std::vector<std::vector<std::size_t>> children;   // per bone
  };

  [[nodiscard]] inline BoneTree boneTree(const Skeleton& skeleton)
  {
    const auto& bones = skeleton.getBones();
    BoneTree tree{ .roots = {}, .children = std::vector<std::vector<std::size_t>>(bones.size()) };

    for (std::size_t i = 0; i < bones.size(); ++i)
    {
      if (bones[i].parent < 0)
      {
        tree.roots.push_back(i);
        continue;
      }

      tree.children[static_cast<std::size_t>(bones[i].parent)].push_back(i);
    }

    return tree;
  }

  [[nodiscard]] inline std::string lengthText(const float seconds)
  {
    char text[32];
    std::snprintf(text, sizeof(text), "%.2f s", static_cast<double>(seconds));

    return text;
  }

  [[nodiscard]] inline std::string boneCountText(const std::size_t bones)
  {
    return std::to_string(bones) + (bones == 1 ? " bone" : " bones");
  }

  // The line a tile's tooltip shows; empty for another kind of asset or one that cannot be read.
  [[nodiscard]] inline std::string tileSummary(const AssetRegistry& assets, const uuids::uuid& uuid)
  {
    if (const auto skeleton = assets.skeleton(uuid))
    {
      return boneCountText(skeleton->skeleton.getBones().size());
    }

    const auto clip = assets.animationClip(uuid);
    if (!clip)
    {
      return {};
    }

    const auto skeleton = assets.skeleton(clip->skeleton);
    const auto bones = skeleton ? animatedBoneCount(skeleton->skeleton, clip->clip) : 0;

    return lengthText(clip->clip.duration) + ", " + boneCountText(bones);
  }

  // The model the Inspector's view shows for a selected asset, asked every frame: a clip's is looked up again only
  // after the registry changed.
  class PreviewedModel {
  public:
    [[nodiscard]] std::optional<uuids::uuid> of(const AssetRegistry& assets, const uuids::uuid& selected)
    {
      const auto* record = assets.getByUUID(selected);
      if (!record)
      {
        return std::nullopt;
      }

      if (record->type == AssetType::Model)
      {
        return selected;
      }

      const auto clip = assets.animationClip(selected);

      return clip ? ofSkeleton(assets, clip->skeleton) : std::nullopt;
    }

    [[nodiscard]] std::optional<uuids::uuid> ofSkeleton(const AssetRegistry& assets, const uuids::uuid& skeleton)
    {
      if (m_version != assets.getVersion() || m_skeleton != skeleton)
      {
        m_version = assets.getVersion();
        m_skeleton = skeleton;
        m_model = previewModel(assets, skeleton);
      }

      return m_model;
    }

  private:
    std::optional<std::size_t> m_version;
    uuids::uuid m_skeleton;
    std::optional<uuids::uuid> m_model;
  };
}

#endif //ANIMATIONASSETDETAILS_H
