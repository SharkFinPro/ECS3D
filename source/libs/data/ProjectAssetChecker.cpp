#include "ProjectAssetChecker.h"
#include "NewUuid.h"
#include "ProjectChecker.h"
#include "ProjectPaths.h"
#include "particles/ParticleEffect.h"
#include <nlohmann/json.hpp>
#include <cstddef>
#include <exception>
#include <utility>
#include <vector>

namespace {
  using json = nlohmann::json;
  using projectSchema::childPath;
  using projectSchema::itemPath;
  using projectSchema::uuidOf;

  // A particle effect with every optional part set, so its JSON names every key.
  [[nodiscard]] json fullEffect()
  {
    ParticleLayer layer;
    layer.bursts.push_back({});
    layer.colorOverLife.push_back({});
    layer.sizeOverLife.push_back({});
    layer.speedOverLife.push_back({});
    layer.texture = newUuid();

    return ParticleEffect{ { layer } }.serialize();
  }

  // One record of every asset list, as the registry writes it.
  [[nodiscard]] json sampleRecords()
  {
    AssetRegistry registry;
    for (const auto& [key, type] : projectAssetLists)
    {
      const auto uuid = newUuid();
      AssetRecord record{ .uuid = uuid, .type = type, .path = key, .displayName = "Sample" };
      // A terrain record is refused unless its path is the canonical one and it has no class name or body.
      record.path = type == AssetType::Terrain ? terrainAssetPath(uuid) : record.path;
      record.className = type == AssetType::Script ? "Sample" : "";
      record.body = type == AssetType::ParticleEffect ? fullEffect().dump() : "";
      record.body = type == AssetType::Prefab ? "{}" : record.body;
      registry.registerAsset(record);
    }

    return registry.serialize();
  }

  // A key is required when the registry cannot load a record without it. A record with no body loads as nothing.
  [[nodiscard]] std::vector<std::string> requiredRecordKeys(const std::string& list, const json& sample)
  {
    std::vector<std::string> required;
    for (const auto& key : projectSchema::keysOf(sample))
    {
      json record = sample;
      record.erase(key);
      try
      {
        AssetRegistry registry;
        registry.loadFromJSON({ { list, json::array({ record }) } });
        if (key == "body")
        {
          required.push_back(key);
        }
      }
      catch (const std::exception&)
      {
        required.push_back(key);
      }
    }

    return required;
  }
}

ProjectAssetChecker::ProjectAssetChecker(std::shared_ptr<ComponentRegistry> componentRegistry)
  : m_componentRegistry(std::move(componentRegistry))
{}

ProjectProblems ProjectAssetChecker::check(const json& assets)
{
  *this = ProjectAssetChecker(m_componentRegistry);
  collectSceneIds(assets);

  for (const auto& [key, type] : projectAssetLists)
  {
    // The registry reads a null list as an empty one.
    if (!assets.contains(key) || assets.at(key).is_null())
    {
      continue;
    }

    const std::string path = childPath("assets", key);
    const json& records = assets.at(key);
    if (!records.is_array())
    {
      error(path, "expected an array");
      continue;
    }

    for (std::size_t i = 0; i < records.size(); ++i)
    {
      checkRecord(key, records[i], itemPath(path, i));
    }
  }

  return m_problems;
}

void ProjectAssetChecker::error(const std::string& path, const std::string& message)
{
  m_problems.push_back({ path, message });
}

// A scene is an asset too, so no record may take its uuid.
void ProjectAssetChecker::collectSceneIds(const json& assets)
{
  if (!assets.contains("scenes") || !assets.at("scenes").is_array())
  {
    return;
  }

  for (const auto& scene : assets.at("scenes"))
  {
    if (const auto uuid = scene.is_object() && scene.contains("uuid") ? uuidOf(scene.at("uuid")) : std::nullopt)
    {
      m_ids.insert(*uuid);
    }
  }
}

void ProjectAssetChecker::checkRecord(const std::string& list, const json& record, const std::string& path)
{
  static const json samples = sampleRecords();
  json sample = samples.at(list).at(0);
  if (!record.is_object())
  {
    error(path, "expected an object");
    return;
  }

  for (const auto& key : requiredRecordKeys(list, sample))
  {
    if (!record.contains(key))
    {
      error(childPath(path, key), "missing required key");
    }
  }

  // A body has a check of its own.
  if (sample.contains("body"))
  {
    sample["body"] = nullptr;
  }

  projectSchema::checkShape(record, sample, path, m_problems);
  checkUuid(record, path);
  checkName(list, record, path);
  if (record.contains("body"))
  {
    checkBody(list, record.at("body"), childPath(path, "body"));
  }
}

void ProjectAssetChecker::checkUuid(const json& record, const std::string& path)
{
  if (!record.contains("uuid"))
  {
    return;
  }

  const auto uuid = uuidOf(record.at("uuid"));
  if (!uuid)
  {
    error(childPath(path, "uuid"), "not a uuid: " + projectSchema::describe(record.at("uuid")));
  }
  else if (!m_ids.insert(*uuid).second)
  {
    error(childPath(path, "uuid"), "duplicate uuid " + uuids::to_string(*uuid));
  }
}

// The registry keys a record by its file path, or by its name when it has no file.
void ProjectAssetChecker::checkName(const std::string& list, const json& record, const std::string& path)
{
  const char* nameKey = record.contains("filePath") ? "filePath" : "name";
  if (!record.contains(nameKey) || !record.at(nameKey).is_string())
  {
    return;
  }

  const std::string name = record.at(nameKey);
  if (!m_names.insert(name).second)
  {
    error(childPath(path, nameKey), "already used by another asset, so this one is dropped: " + name);
  }

  const auto uuid = record.contains("uuid") ? uuidOf(record.at("uuid")) : std::nullopt;
  if (list == "terrains" && uuid && name != terrainAssetPath(*uuid))
  {
    error(childPath(path, nameKey), "a terrain's path is " + terrainAssetPath(*uuid));
  }
  else if (record.contains("filePath") && !isProjectRelativeAssetPath(name))
  {
    error(childPath(path, nameKey), "must be a relative path inside the project");
  }
}

void ProjectAssetChecker::checkBody(const std::string& list, const json& body, const std::string& path)
{
  if (list == "particleEffects")
  {
    checkEffectBody(body, path);
  }
  else if (list == "prefabs")
  {
    const ProjectProblems found = ProjectChecker(m_componentRegistry).checkBody(body, path);
    m_problems.insert(m_problems.end(), found.begin(), found.end());
  }
}

void ProjectAssetChecker::checkEffectBody(const json& body, const std::string& path)
{
  static const json sample = fullEffect();
  projectSchema::checkKeys(body, sample, path, m_problems);

  std::vector<std::string> warnings;
  if (!ParticleEffect::loadFromJSON(body, &warnings))
  {
    error(path, "not a particle effect: it needs a non-empty \"layers\" array");
  }

  for (const auto& message : warnings)
  {
    error(path, message);
  }
}
