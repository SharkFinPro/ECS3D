#include "PhysicsMaterial.h"
#include "AssetRegistry.h"
#include <nlohmann/json.hpp>
#include <cmath>

namespace {
  std::optional<float> readValue(const nlohmann::json& body, const char* key, const float highest)
  {
    const auto it = body.find(key);
    if (it == body.end() || !it->is_number())
    {
      return std::nullopt;
    }

    // Checked as the float it becomes, since a large double turns infinite.
    const float value = it->get<float>();
    if (!std::isfinite(value) || value < 0.0f || value > highest)
    {
      return std::nullopt;
    }

    return value;
  }
}

nlohmann::json PhysicsMaterial::serialize() const
{
  return { { "friction", friction }, { "bounciness", bounciness } };
}

std::optional<PhysicsMaterial> PhysicsMaterial::loadFromJSON(const nlohmann::json& body)
{
  if (!body.is_object())
  {
    return std::nullopt;
  }

  const auto friction = readValue(body, "friction", std::numeric_limits<float>::max());
  const auto bounciness = readValue(body, "bounciness", 1.0f);
  if (!friction || !bounciness)
  {
    return std::nullopt;
  }

  return PhysicsMaterial{ *friction, *bounciness };
}

void PhysicsMaterialTable::refresh(const AssetRegistry& registry)
{
  if (registry.getVersion() == m_version)
  {
    return;
  }

  m_version = registry.getVersion();
  m_materials.clear();

  for (const auto& [uuid, record] : registry.getAssets())
  {
    if (record.type != AssetType::PhysicsMaterial)
    {
      continue;
    }

    const auto body = nlohmann::json::parse(record.body, nullptr, false);
    if (const auto material = PhysicsMaterial::loadFromJSON(body))
    {
      m_materials.emplace(uuid, *material);
    }
  }
}

const PhysicsMaterial* PhysicsMaterialTable::find(const uuids::uuid& uuid) const
{
  const auto it = m_materials.find(uuid);

  return it != m_materials.end() ? &it->second : nullptr;
}
