#include "ProjectReferenceChecker.h"
#include "ProjectAssetChecker.h"
#include "ScriptObjectReferences.h"
#include "objects/Object.h"
#include <nlohmann/json.hpp>
#include <uuid.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace {
  using json = nlohmann::json;
  using projectSchema::childPath;
  using projectSchema::itemPath;
  using projectSchema::uuidOf;

  using Ids = std::unordered_set<uuids::uuid>;

  struct Reference {
    const char* key;
    AssetType type;
    const char* what;
    const char* component = nullptr;   // the one component the field means this in; nullptr: any
  };

  constexpr std::array<Reference, 9> assetReferences{{
    { "modelUUID", AssetType::Model, "model" }, { "textureUUID", AssetType::Texture, "texture" },
    { "specularMapUUID", AssetType::Texture, "texture" }, { "sourceModel", AssetType::Model, "model" },
    { "terrainUUID", AssetType::Terrain, "terrain" },
    { "clip", AssetType::AnimationClip, "animation clip", "Animator" }, { "clip", AssetType::Audio, "sound" },
    { "effect", AssetType::ParticleEffect, "particle effect" },
    { "material", AssetType::PhysicsMaterial, "physics material" }
  }};

  struct Project {
    std::unordered_map<uuids::uuid, AssetType> assets;
    Ids sceneObjects;
    ProjectProblems& problems;

    [[nodiscard]] bool hasAsset(const uuids::uuid& uuid, const AssetType type) const
    {
      const auto it = assets.find(uuid);
      return it != assets.end() && it->second == type;
    }
  };

  [[nodiscard]] const json& member(const json& value, const char* key)
  {
    static const json none;
    return value.is_object() && value.contains(key) ? value.at(key) : none;
  }

  [[nodiscard]] const json& arrayIn(const json& value, const char* key)
  {
    static const json empty = json::array();
    const json& found = member(value, key);
    return found.is_array() ? found : empty;
  }

  // The nil uuid means none.
  [[nodiscard]] std::optional<uuids::uuid> referenceOf(const json& value)
  {
    const auto uuid = uuidOf(value);
    return uuid && !uuid->is_nil() ? uuid : std::nullopt;
  }

  // Every uuid an asset has once loaded, scenes included.
  [[nodiscard]] std::unordered_map<uuids::uuid, AssetType> assetIds(const json& assets)
  {
    std::unordered_map<uuids::uuid, AssetType> ids;
    std::set<std::string> scriptClasses;
    for (const auto& [key, type] : projectAssetLists)
    {
      for (const auto& record : arrayIn(assets, key))
      {
        const bool dropped = type == AssetType::Script && isRepeatedScriptClass(record, scriptClasses);
        if (const auto uuid = uuidOf(member(record, "uuid")); uuid && !dropped)
        {
          ids.emplace(*uuid, type);
        }
      }
    }

    for (const auto& scene : arrayIn(assets, "scenes"))
    {
      if (const auto uuid = uuidOf(member(scene, "uuid")))
      {
        ids.emplace(*uuid, AssetType::Scene);
      }
    }

    return ids;
  }

  void collectObjects(const json& object, Ids& into, const std::size_t depth)
  {
    if (const auto uuid = uuidOf(member(object, "uuid")))
    {
      into.insert(*uuid);
    }

    if (depth >= maxObjectDepth)
    {
      return;
    }

    for (const auto& child : arrayIn(object, "children"))
    {
      collectObjects(child, into, depth + 1);
    }
  }

  // Null for a field that names no asset.
  [[nodiscard]] const Reference* assetReferenceFor(const json& component, const std::string& key)
  {
    const json& type = member(component, "type");
    const auto it = std::ranges::find_if(assetReferences, [&key, &type](const Reference& entry) {
      return key == entry.key && (entry.component == nullptr || type == entry.component);
    });
    return it != assetReferences.end() ? &*it : nullptr;
  }

  void checkField(Project& project, const Ids& objects, const json& component, const std::string& key,
                  const json& value, const std::string& path)
  {
    const Reference* reference = assetReferenceFor(component, key);
    const bool toObject = reference == nullptr;
    if ((toObject && key != "connectedObject") || !value.is_string() || value == "")
    {
      return;
    }

    // Text that is no uuid is reported with the component.
    const auto uuid = referenceOf(value);
    if (uuid && (toObject ? !objects.contains(*uuid) : !project.hasAsset(*uuid, reference->type)))
    {
      const std::string what = toObject ? "object here" : reference->what;
      project.problems.push_back({ path, "no " + what + " has this uuid", true });
    }
  }

  // Empty text and the nil uuid mean none; any other text has to be the uuid of an object here.
  [[nodiscard]] bool namesNoObject(const Ids& objects, const json& value)
  {
    if (!value.is_string() || value.get<std::string>().empty())
    {
      return false;
    }

    const auto uuid = uuidOf(value);

    return !uuid || (!uuid->is_nil() && !objects.contains(*uuid));
  }

  // A script field holds text, so unless marked as naming an object only text that reads as a uuid is a reference.
  void checkScriptField(Project& project, const Ids& objects, const json& field, const std::string& path)
  {
    forEachScriptValue(field, member(field, "value"), "",
      [&](const json& descriptor, const json& value, const std::string& suffix) {
        if (isScriptObjectReference(descriptor))
        {
          if (namesNoObject(objects, value))
          {
            project.problems.push_back({ path + suffix, "no object here has this uuid", true });
          }
          return;
        }

        const auto uuid = referenceOf(value);
        if (uuid && !project.assets.contains(*uuid) && !objects.contains(*uuid)
            && !project.sceneObjects.contains(*uuid))
        {
          project.problems.push_back({ path + suffix, "no asset or object has this uuid", true });
        }
      });
  }

  void checkScripts(Project& project, const Ids& objects, const json& scripts, const std::string& path)
  {
    for (std::size_t i = 0; i < scripts.size(); ++i)
    {
      const json& fields = arrayIn(scripts[i], "fields");
      for (std::size_t f = 0; f < fields.size(); ++f)
      {
        checkScriptField(project, objects, fields[f],
                         childPath(itemPath(childPath(itemPath(path, i), "fields"), f), "value"));
      }
    }
  }

  void checkObject(Project& project, const Ids& objects, const json& object, const std::string& path,
                   const std::size_t depth)
  {
    const json& components = arrayIn(object, "components");
    for (std::size_t i = 0; i < components.size(); ++i)
    {
      if (!components[i].is_object())
      {
        continue;
      }

      const std::string at = itemPath(childPath(path, "components"), i);
      for (const auto& [key, value] : components[i].items())
      {
        checkField(project, objects, components[i], key, value, childPath(at, key));
      }
    }

    checkScripts(project, objects, arrayIn(object, "scripts"), childPath(path, "scripts"));

    const json& children = arrayIn(object, "children");
    for (std::size_t i = 0; depth < maxObjectDepth && i < children.size(); ++i)
    {
      checkObject(project, objects, children[i], itemPath(childPath(path, "children"), i), depth + 1);
    }
  }

  void checkScene(Project& project, const json& scene, const std::string& path)
  {
    Ids objects;
    const json& list = arrayIn(scene, "objects");
    for (const auto& object : list)
    {
      collectObjects(object, objects, 0);
    }

    for (std::size_t i = 0; i < list.size(); ++i)
    {
      checkObject(project, objects, list[i], itemPath(childPath(path, "objects"), i), 0);
    }

    checkScripts(project, objects, arrayIn(scene, "scripts"), childPath(path, "scripts"));
  }

  // A prefab may be joined to an object of the scene it is spawned into.
  void checkPrefabs(Project& project, const json& prefabs)
  {
    for (std::size_t i = 0; i < prefabs.size(); ++i)
    {
      const json& body = member(prefabs[i], "body");
      Ids objects = project.sceneObjects;
      collectObjects(body, objects, 0);
      checkObject(project, objects, body, childPath(itemPath("assets.prefabs", i), "body"), 0);
    }
  }

  void checkEffectTextures(Project& project, const json& effects)
  {
    for (std::size_t i = 0; i < effects.size(); ++i)
    {
      const json& layers = arrayIn(member(effects[i], "body"), "layers");
      for (std::size_t l = 0; l < layers.size(); ++l)
      {
        const auto texture = referenceOf(member(layers[l], "texture"));
        if (texture && !project.hasAsset(*texture, AssetType::Texture))
        {
          const std::string body = childPath(itemPath("assets.particleEffects", i), "body");
          project.problems.push_back({ childPath(itemPath(childPath(body, "layers"), l), "texture"),
                                       "no texture has this uuid", true });
        }
      }
    }
  }

  // The skeleton the body of the clip record with this uuid names.
  [[nodiscard]] std::optional<uuids::uuid> skeletonOfClip(const json& clips, const uuids::uuid& clip)
  {
    const auto found = std::ranges::find_if(clips, [&clip](const json& record) {
      return uuidOf(member(record, "uuid")) == clip;
    });

    return found != clips.end() ? referenceOf(member(member(*found, "body"), "skeleton")) : std::nullopt;
  }

  void checkBlendSpaceClips(Project& project, const json& body, const json& clips, const std::string& path)
  {
    const auto skeleton = referenceOf(member(body, "skeleton"));
    const json& entries = arrayIn(body, "entries");
    for (std::size_t i = 0; i < entries.size(); ++i)
    {
      const auto clip = referenceOf(member(entries[i], "clip"));
      if (!clip)
      {
        continue;
      }

      const std::string at = childPath(itemPath(childPath(path, "entries"), i), "clip");
      if (!project.hasAsset(*clip, AssetType::AnimationClip))
      {
        project.problems.push_back({ at, "no animation clip has this uuid", true });
      }
      else if (skeletonOfClip(clips, *clip) != skeleton)
      {
        project.problems.push_back({ at, "this clip belongs to another skeleton", true });
      }
    }
  }

  void checkBlendSpaces(Project& project, const json& spaces, const json& clips)
  {
    for (std::size_t i = 0; i < spaces.size(); ++i)
    {
      const json& body = member(spaces[i], "body");
      const std::string path = childPath(itemPath("assets.blendSpaces", i), "body");
      const auto skeleton = referenceOf(member(body, "skeleton"));
      if (skeleton && !project.hasAsset(*skeleton, AssetType::Skeleton))
      {
        project.problems.push_back({ childPath(path, "skeleton"), "no skeleton has this uuid", true });
      }

      checkBlendSpaceClips(project, body, clips, path);
    }
  }

  void checkModelSkeletons(Project& project, const json& models)
  {
    for (std::size_t i = 0; i < models.size(); ++i)
    {
      const auto skeleton = referenceOf(member(models[i], "skeleton"));
      if (skeleton && !project.hasAsset(*skeleton, AssetType::Skeleton))
      {
        project.problems.push_back({ childPath(itemPath("assets.models", i), "skeleton"),
                                     "no skeleton has this uuid", true });
      }
    }
  }

  void checkCurrentScene(Project& project, const json& document)
  {
    const auto current = referenceOf(member(document, "currentSceneUUID"));
    const bool found = std::ranges::any_of(arrayIn(member(document, "assets"), "scenes"), [&current](const json& scene) {
      return uuidOf(member(scene, "uuid")) == current;
    });

    if (current && !found)
    {
      project.problems.push_back({ "currentSceneUUID", "names no scene, so none is loaded", true });
    }
  }
}

bool isReferenceField(const std::string& key)
{
  return key == "connectedObject" ||
         std::ranges::any_of(assetReferences, [&key](const Reference& entry) { return key == entry.key; });
}

void checkProjectReferences(const json& document, ProjectProblems& problems)
{
  const json& assets = member(document, "assets");
  Project project{ assetIds(assets), {}, problems };

  const json& scenes = arrayIn(assets, "scenes");
  for (const auto& scene : scenes)
  {
    for (const auto& object : arrayIn(scene, "objects"))
    {
      collectObjects(object, project.sceneObjects, 0);
    }
  }

  for (std::size_t i = 0; i < scenes.size(); ++i)
  {
    checkScene(project, scenes[i], itemPath("assets.scenes", i));
  }

  checkPrefabs(project, arrayIn(assets, "prefabs"));
  checkEffectTextures(project, arrayIn(assets, "particleEffects"));
  checkModelSkeletons(project, arrayIn(assets, "models"));
  checkBlendSpaces(project, arrayIn(assets, "blendSpaces"), arrayIn(assets, "animationClips"));
  checkCurrentScene(project, document);
}
