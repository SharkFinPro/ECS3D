#include "ProjectAssetChecker.h"
#include "NewUuid.h"
#include "ProjectChecker.h"
#include "ProjectPaths.h"
#include "assets/PhysicsMaterial.h"
#include "particles/ParticleEffect.h"
#include "scenes/SceneManager.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cctype>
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

  // A skeleton, clip, ragdoll or blend space record with every optional part set.
  [[nodiscard]] AssetRecord animationSample(const AssetType type, const uuids::uuid& model)
  {
    if (type == AssetType::Skeleton)
    {
      return makeSkeletonRecord(model, Skeleton::create({ Bone{ .name = "Sample" } }).value());
    }

    if (type == AssetType::Ragdoll)
    {
      return makeRagdollRecord(model, { { RagdollBody{ .bone = "Sample" } } });
    }

    if (type == AssetType::BlendSpace)
    {
      const auto clip = newUuid();

      return makeBlendSpaceRecord(newUuid(), "Sample",
                                  { animationAssetId(model, "skeleton"), { { clip, 0.0f }, { clip, 1.0f } } });
    }

    const BoneTrack track{ "Sample", { glm::quat(1.0f, 0.0f, 0.0f, 0.0f) }, { glm::vec3(0.0f) }, { 1.0f } };

    auto record = makeClipRecord(model, { .name = "Sample", .duration = 1.0f, .tracks = { track } });
    markSeparateClip(record);

    return record;
  }

  // One record of every asset list, as the registry writes it.
  [[nodiscard]] json sampleRecords()
  {
    AssetRegistry registry;
    const auto model = newUuid();
    for (const auto& [key, type] : projectAssetLists)
    {
      if (isAnimationAsset(type))
      {
        AssetRecord record = animationSample(type, model);
        record.displayName = "Sample";
        registry.registerAsset(record);
        continue;
      }

      const auto uuid = newUuid();
      AssetRecord record{ .uuid = uuid, .type = type, .path = key, .displayName = "Sample" };
      // A terrain record is refused unless its path is the canonical one and it has no class name or body.
      record.path = type == AssetType::Terrain ? terrainAssetPath(uuid) : record.path;
      record.className = type == AssetType::Script ? "Sample" : "";
      record.body = type == AssetType::ParticleEffect ? fullEffect().dump() : "";
      record.body = type == AssetType::Prefab ? "{}" : record.body;
      record.body = type == AssetType::PhysicsMaterial ? PhysicsMaterial{}.serialize().dump() : record.body;
      record.skeleton = type == AssetType::Model ? model : uuids::uuid{};
      registry.registerAsset(record);
    }

    return registry.serialize();
  }

  [[nodiscard]] const json& samples()
  {
    static const json records = sampleRecords();

    return records;
  }

  // A key is required when the registry cannot load a record without it. A record with no body loads as nothing.
  [[nodiscard]] std::vector<std::string> requiredRecordKeys(const std::string& list, const json& sample)
  {
    std::vector<std::string> required;
    for (const auto& key : projectSchema::keysOf(sample))
    {
      // The loader reads an absent body as null and does not throw.
      if (key == "body")
      {
        required.push_back(key);
        continue;
      }

      json record = sample;
      record.erase(key);
      try
      {
        AssetRegistry registry;
        json assets = { { list, json::array({ record }) } };
        if (list == "animationClips" || list == "ragdolls")
        {
          assets["skeletons"] = samples().at("skeletons");
        }
        registry.loadFromJSON(assets);
      }
      catch (const std::exception&)
      {
        required.push_back(key);
      }
    }

    return required;
  }

  [[nodiscard]] bool isAbsoluteAssetPath(const std::string& path)
  {
    const bool drive = path.size() > 2 && std::isalpha(static_cast<unsigned char>(path[0])) != 0 && path[1] == ':'
                       && (path[2] == '/' || path[2] == '\\');

    return drive || path.starts_with('/') || path.starts_with('\\');
  }

  // An absolute path loads, but only finds its file where that path exists.
  [[nodiscard]] ProjectProblem outsidePathProblem(const std::string& path, const std::string& name)
  {
    if (isAbsoluteAssetPath(name))
    {
      return { path, "an absolute path is not portable", true };
    }

    return { path, "must be a relative path inside the project" };
  }
}

bool isRepeatedScriptClass(const json& record, std::set<std::string>& classes)
{
  if (!record.is_object() || !record.contains("className") || !record.at("className").is_string())
  {
    return false;
  }

  const std::string className = record.at("className");

  return !className.empty() && !classes.insert(className).second;
}

ProjectAssetChecker::ProjectAssetChecker(std::shared_ptr<ComponentRegistry> componentRegistry,
                                         const bool uuidsReplaced)
  : m_componentRegistry(std::move(componentRegistry)),
    m_uuidsReplaced(uuidsReplaced)
{}

ProjectProblems ProjectAssetChecker::check(const json& assets)
{
  *this = ProjectAssetChecker(m_componentRegistry, m_uuidsReplaced);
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

  checkSceneNames(assets);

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

// The loader keys a scene by its name, as it does a record, and renames one whose name is taken.
void ProjectAssetChecker::checkSceneNames(const json& assets)
{
  if (!assets.contains("scenes") || !assets.at("scenes").is_array())
  {
    return;
  }

  const json& scenes = assets.at("scenes");
  for (std::size_t i = 0; i < scenes.size(); ++i)
  {
    if (!scenes[i].is_object() || !scenes[i].contains("name") || !scenes[i].at("name").is_string())
    {
      continue;
    }

    const std::string name = scenes[i].at("name");
    const std::string loaded = SceneManager::uniqueName(name, [this](const std::string& candidate) {
      return m_names.contains(candidate);
    });

    // An empty name is replaced whether or not anything else has it.
    if (!name.empty() && loaded != name)
    {
      m_problems.push_back({ childPath(itemPath("assets.scenes", i), "name"),
                             "another scene or asset has this name, so it loads as " + loaded, true });
    }

    m_names.insert(loaded);
  }
}

void ProjectAssetChecker::checkRecord(const std::string& list, const json& record, const std::string& path)
{
  json sample = samples().at(list).at(0);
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
  checkUuid(list, record, path);
  checkName(list, record, path);
  if (list == "scripts" && isRepeatedScriptClass(record, m_scriptClasses))
  {
    error(childPath(path, "className"), "another script record has this class, so this one is dropped");
  }

  if (record.contains("body"))
  {
    checkBody(list, record.at("body"), childPath(path, "body"));
  }

  // Only a model's sample has the key; another value type is reported by the shape check.
  if (sample.contains("skeleton") && record.contains("skeleton") && record.at("skeleton").is_string()
      && !uuidOf(record.at("skeleton")))
  {
    error(childPath(path, "skeleton"), "not a uuid: " + projectSchema::describe(record.at("skeleton")));
  }

  if (list == "skeletons" || list == "animationClips" || list == "ragdolls" || list == "blendSpaces")
  {
    checkAnimationRecord(list, record, path);
  }
}

// Says what the registry would refuse, in its words.
void ProjectAssetChecker::checkAnimationRecord(const std::string& list, const json& record, const std::string& path)
{
  if (!record.contains("body"))
  {
    return;
  }

  projectSchema::checkKeys(record.at("body"), samples().at(list).at(0).at("body"), childPath(path, "body"), m_problems);

  const auto uuid = record.contains("uuid") ? uuidOf(record.at("uuid")) : std::nullopt;
  if (!uuid || !record.contains("name") || !record.at("name").is_string())
  {
    return;
  }

  const auto entry = std::ranges::find_if(projectAssetLists,
                                           [&list](const ProjectAssetList& held) { return held.key == list; });
  const AssetRecord loaded{ .uuid = *uuid, .type = entry->type, .path = record.at("name"),
                            .body = record.at("body").dump() };
  ParsedAnimationAsset parsed;
  if (const auto problem = animationRecordProblem(m_skeletons, loaded, &parsed))
  {
    error(path, *problem);
  }
  else if (loaded.type == AssetType::Skeleton)
  {
    m_skeletons.registerAsset(loaded);
  }
  else if (parsed.ragdoll)
  {
    warnMissingBones(*parsed.ragdoll, path);
  }
}

void ProjectAssetChecker::warnMissingBones(const RagdollAsset& ragdoll, const std::string& path)
{
  const auto skeleton = m_skeletons.skeleton(ragdoll.skeleton);
  const auto links = bindRagdoll(ragdoll.ragdoll, skeleton->skeleton).links;
  const auto bodies = childPath(childPath(path, "body"), "bodies");
  for (std::size_t i = 0; i < links.size(); ++i)
  {
    if (links[i].bone < 0)
    {
      m_problems.push_back({ childPath(itemPath(bodies, i), "bone"),
                             "the skeleton has no bone of this name, so the body is ignored", true });
    }
  }
}

void ProjectAssetChecker::checkUuid(const std::string& list, const json& record, const std::string& path)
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
  else if (list == "terrains" && uuid->is_nil())
  {
    error(childPath(path, "uuid"), "a terrain with the nil uuid is dropped");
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
    m_problems.push_back(outsidePathProblem(childPath(path, nameKey), name));
  }
}

void ProjectAssetChecker::checkBody(const std::string& list, const json& body, const std::string& path)
{
  if (list == "particleEffects")
  {
    checkEffectBody(body, path);
  }
  else if (list == "physicsMaterials")
  {
    checkMaterialBody(body, path);
  }
  else if (list == "prefabs")
  {
    const ProjectProblems found = ProjectChecker(m_componentRegistry).checkBody(body, path, m_uuidsReplaced);
    m_problems.insert(m_problems.end(), found.begin(), found.end());
  }
}

void ProjectAssetChecker::checkMaterialBody(const json& body, const std::string& path)
{
  projectSchema::checkKeys(body, PhysicsMaterial{}.serialize(), path, m_problems);

  if (!PhysicsMaterial::loadFromJSON(body))
  {
    error(path, "not a physics material: it needs a \"friction\" of 0 or more and a \"bounciness\" of 0 to 1");
  }
}

void ProjectAssetChecker::checkEffectBody(const json& body, const std::string& path)
{
  static const json sample = fullEffect();
  projectSchema::checkKeys(body, sample, path, m_problems);

  json known = body;
  const auto version = body.find("version");
  if (version != body.end() && version->is_number() && version->get<double>() > sample.at("version").get<double>())
  {
    m_problems.push_back({ childPath(path, "version"), "written by a newer build, loading what is known", true });
    known.erase("version");
  }

  std::vector<std::string> warnings;
  if (!ParticleEffect::loadFromJSON(known, &warnings))
  {
    error(path, "not a particle effect: it needs a non-empty \"layers\" array");
  }

  for (const auto& message : warnings)
  {
    error(path, message);
  }
}
