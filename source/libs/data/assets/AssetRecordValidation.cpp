#include "AssetRecordValidation.h"
#include "PhysicsMaterial.h"
#include "ProjectPaths.h"
#include "particles/ParticleEffect.h"
#include <nlohmann/json.hpp>
#include <uuid.h>

namespace
{
  bool isLoadablePrefabBody(const std::string& body)
  {
    const auto parsed = nlohmann::json::parse(body, nullptr, false);

    return parsed.is_object() && parsed.contains("name") && parsed.at("name").is_string() &&
           parsed.contains("components") && parsed.at("components").is_array() &&
           parsed.contains("scripts") && parsed.at("scripts").is_array();
  }

  std::optional<std::string> refuseFilePath(const nlohmann::json& asset, const std::string& type)
  {
    const std::string path = asset.value("path", std::string{});
    if (path.empty() && type == "script" && !asset.value("className", std::string{}).empty())
    {
      return std::nullopt;
    }

    if (!isProjectRelativeAssetPath(path))
    {
      return "its path is empty, absolute or leaves the project";
    }

    return std::nullopt;
  }
}

bool isLoadableEffectBody(const std::string& body)
{
  const auto parsed = nlohmann::json::parse(body, nullptr, false);

  return !parsed.is_discarded() && ParticleEffect::loadFromJSON(parsed, nullptr).has_value();
}

bool isLoadablePhysicsMaterialBody(const std::string& body)
{
  const auto parsed = nlohmann::json::parse(body, nullptr, false);

  return !parsed.is_discarded() && PhysicsMaterial::loadFromJSON(parsed).has_value();
}

std::optional<std::string> refuseAddedAssetReason(const nlohmann::json& asset)
{
  const auto uuid = uuids::uuid::from_string(asset.value("uuid", std::string{}));
  if (!uuid.has_value() || uuid->is_nil())
  {
    return "its uuid is missing or nil";
  }

  for (const char* key : { "name", "displayName" })
  {
    if (asset.value(key, std::string{}).size() > maxAssetNameLength)
    {
      return std::string("its ") + key + " is longer than " + std::to_string(maxAssetNameLength) + " bytes";
    }
  }

  const std::string type = asset.value("assetType", std::string{});
  if (type == "model" || type == "texture" || type == "script" || type == "terrain" || type == "audio")
  {
    return refuseFilePath(asset, type);
  }

  if (type == "prefab" && !isLoadablePrefabBody(asset.value("body", std::string{})))
  {
    return "its body is not a prefab";
  }

  if (type == "particleEffect" && !isLoadableEffectBody(asset.value("body", std::string{})))
  {
    return "its body is not a particle effect";
  }

  if (type == "physicsMaterial" && !isLoadablePhysicsMaterialBody(asset.value("body", std::string{})))
  {
    return "its body is not a physics material";
  }

  return std::nullopt;
}
