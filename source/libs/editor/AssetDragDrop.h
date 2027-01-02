#ifndef ASSETDRAGDROP_H
#define ASSETDRAGDROP_H

#include <assets/AssetRegistry.h>
#include <cstring>
#include <optional>
#include <string_view>
#include <uuid.h>

// Shared ImGui drag-drop payload ids for asset references. The payload data is the asset's uuid as a
// string. Type-specific ids let a drop target (e.g. the ModelRenderer's model slot) accept only the
// right asset kind without needing the AssetRegistry to validate it.
namespace assetDragDrop {
  inline constexpr const char* model = "asset_model";
  inline constexpr const char* texture = "asset_texture";
  inline constexpr const char* script = "asset_script";
  inline constexpr const char* prefab = "asset_prefab";
  inline constexpr const char* scene = "asset_scene";
  inline constexpr const char* particleEffect = "asset_particle_effect";
  inline constexpr const char* audio = "asset_audio";
  inline constexpr const char* physicsMaterial = "asset_physics_material";
  inline constexpr const char* animationClip = "asset_animation_clip";

  [[nodiscard]] inline const char* payloadId(const AssetType type)
  {
    switch (type)
    {
      case AssetType::Model: return model;
      case AssetType::Texture: return texture;
      case AssetType::Script: return script;
      case AssetType::Prefab: return prefab;
      case AssetType::Scene: return scene;
      case AssetType::ParticleEffect: return particleEffect;
      case AssetType::Audio: return audio;
      case AssetType::PhysicsMaterial: return physicsMaterial;
      case AssetType::AnimationClip: return animationClip;
      case AssetType::Terrain:
      case AssetType::Skeleton:
      case AssetType::Ragdoll:
      case AssetType::BlendSpace: return nullptr;
      default: return nullptr;
    }
  }

  [[nodiscard]] inline std::optional<AssetType> typeOfPayload(const char* id)
  {
    if (!id)
    {
      return std::nullopt;
    }

    for (const AssetType type : { AssetType::Model, AssetType::Texture, AssetType::Script, AssetType::Prefab,
                                  AssetType::Scene, AssetType::ParticleEffect, AssetType::Audio,
                                  AssetType::PhysicsMaterial, AssetType::AnimationClip })
    {
      if (std::strcmp(id, payloadId(type)) == 0)
      {
        return type;
      }
    }

    return std::nullopt;
  }

  // The record a slot may show: one of the slot's own type, so another type's uuid reads as empty.
  [[nodiscard]] inline const AssetRecord* slotRecord(const AssetRegistry& registry, const char* id,
                                                     const uuids::uuid& uuid)
  {
    const auto type = typeOfPayload(id);

    return type ? registry.getByUUIDOfType(uuid, *type) : nullptr;
  }

  // What a slot says when it has no record to show: unresolved is for a uuid that names no such asset.
  [[nodiscard]] inline const char* emptySlotName(const uuids::uuid& current, const bool mixed,
                                                 const char* unresolved)
  {
    if (mixed)
    {
      return "Mixed";
    }

    return current.is_nil() ? "None" : unresolved;
  }

  // The scene a dropped payload names, or nothing when the bytes (a uuid string with no terminator) do not
  // parse or the registry holds no Scene record for it. Kept free of ImGui so it can be tested headless.
  [[nodiscard]] inline std::optional<uuids::uuid> sceneFromPayload(const void* data, const int size,
                                                                   const AssetRegistry& registry)
  {
    if (!data || size <= 0)
    {
      return std::nullopt;
    }

    const std::string_view text(static_cast<const char*>(data), static_cast<size_t>(size));
    const auto uuid = uuids::uuid::from_string(text);
    if (!uuid || !registry.getByUUIDOfType(*uuid, AssetType::Scene))
    {
      return std::nullopt;
    }

    return uuid;
  }
}

#endif //ASSETDRAGDROP_H
