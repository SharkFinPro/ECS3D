#ifndef ASSETWIRETYPE_H
#define ASSETWIRETYPE_H

#include "assets/AssetRegistry.h"
#include <string>

// The addAsset blob's "assetType" strings, both directions. Shared by edits/ and Replication.cpp: there is no
// buildAddAsset in Replication.h to borrow the mapping from - the editor assembles that blob itself (see
// EditorApp's addAsset/updatePrefabBody lambdas) and applyAddAsset reads it back.
namespace edits {

[[nodiscard]] inline std::string assetTypeToWireString(const AssetType type)
{
  switch (type)
  {
    case AssetType::Model: return "model";
    case AssetType::Texture: return "texture";
    case AssetType::Script: return "script";
    case AssetType::Prefab: return "prefab";
    case AssetType::Scene: return "scene";
    case AssetType::Terrain: return "terrain";
    case AssetType::ParticleEffect: return "particleEffect";
    case AssetType::Audio: return "audio";
    case AssetType::PhysicsMaterial: return "physicsMaterial";
    case AssetType::Skeleton: return "skeleton";
    case AssetType::AnimationClip: return "animationClip";
    case AssetType::Ragdoll: return "ragdoll";
    case AssetType::BlendSpace: return "blendSpace";
    default: return "";
  }
}

[[nodiscard]] inline AssetType assetTypeFromWireString(const std::string& type)
{
  if (type == "model")
  {
    return AssetType::Model;
  }

  if (type == "texture")
  {
    return AssetType::Texture;
  }

  if (type == "script")
  {
    return AssetType::Script;
  }

  if (type == "prefab")
  {
    return AssetType::Prefab;
  }

  if (type == "scene")
  {
    return AssetType::Scene;
  }

  if (type == "terrain")
  {
    return AssetType::Terrain;
  }

  if (type == "particleEffect")
  {
    return AssetType::ParticleEffect;
  }

  if (type == "audio")
  {
    return AssetType::Audio;
  }

  if (type == "physicsMaterial")
  {
    return AssetType::PhysicsMaterial;
  }

  if (type == "skeleton")
  {
    return AssetType::Skeleton;
  }

  if (type == "animationClip")
  {
    return AssetType::AnimationClip;
  }

  if (type == "ragdoll")
  {
    return AssetType::Ragdoll;
  }

  if (type == "blendSpace")
  {
    return AssetType::BlendSpace;
  }

  return AssetType::Unknown;
}

}

#endif //ASSETWIRETYPE_H
