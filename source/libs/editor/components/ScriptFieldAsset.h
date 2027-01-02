#ifndef SCRIPTFIELDASSET_H
#define SCRIPTFIELDASSET_H

#include <assets/AssetRegistry.h>
#include <nlohmann/json.hpp>
#include <uuid.h>
#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

// The asset type a script field's uuid string names, so it is drawn as that type's slot. Empty for a field that
// is not a string or marks no asset a slot can hold.
[[nodiscard]] inline std::optional<AssetType> scriptFieldAssetType(const nlohmann::json& field)
{
  if (!field.is_object())
  {
    return std::nullopt;
  }

  const auto type = field.find("type");
  const auto asset = field.find("asset");
  if (type == field.end() || !type->is_string() || type->get<std::string>() != "string"
      || asset == field.end() || !asset->is_string())
  {
    return std::nullopt;
  }

  static constexpr std::array<std::pair<std::string_view, AssetType>, 7> kinds{{
    { "prefab", AssetType::Prefab }, { "model", AssetType::Model }, { "texture", AssetType::Texture },
    { "particleEffect", AssetType::ParticleEffect }, { "audio", AssetType::Audio },
    { "physicsMaterial", AssetType::PhysicsMaterial }, { "animationClip", AssetType::AnimationClip }
  }};

  const auto kind = asset->get<std::string>();
  const auto match = std::ranges::find(kinds, std::string_view(kind), &std::pair<std::string_view, AssetType>::first);

  return match == kinds.end() ? std::nullopt : std::optional(match->second);
}

// The uuid a string field value holds, or the nil uuid for a value that is not a string or not a uuid.
[[nodiscard]] inline uuids::uuid scriptFieldUUID(const nlohmann::json& value)
{
  if (!value.is_string())
  {
    return {};
  }

  return uuids::uuid::from_string(value.get<std::string>()).value_or(uuids::uuid{});
}

#endif //SCRIPTFIELDASSET_H
