#include "ProjectChecker.h"
#include "ScriptObjectReferences.h"
#include "ComponentRegistry.h"
#include "ProjectAssetChecker.h"
#include "ProjectReferenceChecker.h"
#include "ProjectSerializer.h"
#include "assets/AssetRegistry.h"
#include "objects/Object.h"
#include "objects/components/Component.h"
#include "scenes/SceneManager.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cstdint>
#include <exception>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {
  using json = nlohmann::json;
  using projectSchema::childPath;
  using projectSchema::describe;
  using projectSchema::itemPath;
  using projectSchema::uuidOf;

  // Keys a loader accepts that no serializer writes.
  [[nodiscard]] std::vector<std::string> legacyKeys(const std::string& component)
  {
    if (component == "LightRenderer")
    {
      return { "isSpotlight" };
    }

    return component == "ParticleEmitter" ? std::vector<std::string>{ "playing" } : std::vector<std::string>{};
  }

  [[nodiscard]] std::vector<std::string> requiredComponentKeys(const ComponentRegistry& registry,
                                                               const std::string& name, const json& sample)
  {
    std::vector<std::string> required;
    for (const auto& key : projectSchema::keysOf(sample))
    {
      json data = sample;
      data.erase(key);
      try
      {
        registry.create(name)->loadFromJSON(data);
      }
      catch (const std::exception&)
      {
        required.push_back(key);
      }
    }

    std::erase_if(required, [](const std::string& key) { return key == "type" || key == "subType"; });
    return required;
  }

  [[nodiscard]] bool isCollider(const json& sample)
  {
    return sample.at("type") == "Collider";
  }

  // Compared as a double, which holds every number past either end closely enough.
  [[nodiscard]] bool isBeyondInt(const json& value)
  {
    if (!value.is_number())
    {
      return false;
    }

    const auto number = value.get<double>();
    return number < std::numeric_limits<std::int32_t>::min() || number > std::numeric_limits<std::int32_t>::max();
  }

  // A value of each script field type. An int's is negative so that it accepts either sign.
  [[nodiscard]] json sampleFieldValue(const json& type)
  {
    static const json samples = { { "float", 0.5 }, { "int", -1 }, { "bool", true }, { "string", "" },
                                  { "vector3", { 0.5, 0.5, 0.5 } }, { "vector2", { 0.5, 0.5 } },
                                  { "enum", "" } };

    return type.is_string() ? samples.value(type.get<std::string>(), json()) : json();
  }
}

ProjectChecker::ProjectChecker(std::shared_ptr<ComponentRegistry> componentRegistry)
  : m_componentRegistry(std::move(componentRegistry))
{}

ProjectProblems ProjectChecker::check(const json& document)
{
  *this = ProjectChecker(m_componentRegistry);

  if (!isProjectDocument(document))
  {
    error("assets", "a project is an object with an \"assets\" object");
    return m_problems;
  }

  checkTopLevel(document);

  const json& scenes = arrayAt(document.at("assets"), "scenes", "assets");
  for (std::size_t i = 0; i < scenes.size(); ++i)
  {
    checkScene(scenes[i], itemPath("assets.scenes", i));
  }

  // A file with no format version has its prefab bodies converted on load, which reads their uuids.
  const auto version = document.find("formatVersion");
  const bool versioned = version != document.end() && version->is_number() && version->get<double>() >= 1;
  const ProjectProblems assetProblems =
    ProjectAssetChecker(m_componentRegistry, versioned).check(document.at("assets"));
  m_problems.insert(m_problems.end(), assetProblems.begin(), assetProblems.end());
  checkProjectReferences(document, m_problems);
  checkLoads(document);

  return m_problems;
}

ProjectProblems ProjectChecker::checkBody(const json& body, const std::string& path, const bool uuidsReplaced)
{
  *this = ProjectChecker(m_componentRegistry);
  m_uuidsReplaced = uuidsReplaced;
  checkObject(body, path, 0);

  return m_problems;
}

void ProjectChecker::error(const std::string& path, const std::string& message)
{
  m_problems.push_back({ path, message });
}

bool ProjectChecker::checkMembers(const json& value, const std::vector<std::string>& required,
                                  const std::vector<std::string>& optional, const std::string& path)
{
  if (!value.is_object())
  {
    error(path, "expected an object");
    return false;
  }

  for (const auto& key : required)
  {
    if (!value.contains(key))
    {
      error(childPath(path, key), "missing required key");
    }
  }

  std::vector<std::string> known = required;
  known.insert(known.end(), optional.begin(), optional.end());
  projectSchema::reportUnknownKeys(value, known, path, m_problems);

  return true;
}

void ProjectChecker::checkMember(const json& value, const char* key, const json& sample, const std::string& path)
{
  if (value.contains(key))
  {
    projectSchema::checkShape(value.at(key), sample, childPath(path, key), m_problems);
  }
}

const json& ProjectChecker::arrayAt(const json& value, const char* key, const std::string& path)
{
  static const json empty = json::array();
  // Every loader reads a null list as an empty one.
  if (!value.contains(key) || value.at(key).is_null())
  {
    return empty;
  }

  if (!value.at(key).is_array())
  {
    error(childPath(path, key), "expected an array");
    return empty;
  }

  return value.at(key);
}

void ProjectChecker::checkUniqueUuid(const json& value, std::unordered_set<uuids::uuid>& seen, const std::string& path)
{
  if (!value.contains("uuid"))
  {
    if (m_uuidsReplaced)
    {
      m_problems.push_back({ childPath(path, "uuid"),
                             "missing: a spawned copy gets one, but the editor cannot show this prefab", true });
    }

    return;
  }

  const auto uuid = uuidOf(value.at("uuid"));
  if (!uuid)
  {
    m_problems.push_back({ childPath(path, "uuid"), "not a uuid: " + describe(value.at("uuid")), m_uuidsReplaced });
  }
  else if (!seen.insert(*uuid).second)
  {
    error(childPath(path, "uuid"), "duplicate uuid " + uuids::to_string(*uuid));
  }
}

void ProjectChecker::checkTopLevel(const json& document)
{
  projectSchema::reportUnknownKeys(document, { "formatVersion", "assets", "currentSceneUUID" }, "", m_problems);
  std::vector<std::string> assetKeys{ "scenes" };
  for (const auto& [key, type] : projectAssetLists)
  {
    assetKeys.emplace_back(key);
  }
  projectSchema::reportUnknownKeys(document.at("assets"), assetKeys, "assets", m_problems);

  checkMember(document, "formatVersion", 1, "");
  const auto version = document.find("formatVersion");
  if (version != document.end() && version->is_number() && version->get<double>() > projectFormatVersion)
  {
    m_problems.push_back({ "formatVersion",
      "written by a newer build (this one knows " + std::to_string(projectFormatVersion) + ")", true });
  }

  checkMember(document, "currentSceneUUID", "", "");
  const auto current = document.find("currentSceneUUID");
  if (current != document.end() && current->is_string() && *current != "" && !uuidOf(*current))
  {
    error("currentSceneUUID", "not a uuid: " + describe(*current));
  }
}

// The loader has the last word on anything the checks above do not know about.
void ProjectChecker::checkLoads(const json& document)
{
  if (!std::ranges::all_of(m_problems, &ProjectProblem::warning))
  {
    return;
  }

  try
  {
    AssetRegistry assetRegistry;
    SceneManager sceneManager;
    ProjectSerializer(&assetRegistry, &sceneManager, m_componentRegistry).deserialize(document);
  }
  catch (const std::exception& e)
  {
    error("project", std::string("does not load: ") + e.what());
  }
}

void ProjectChecker::checkScene(const json& scene, const std::string& path)
{
  if (!checkMembers(scene, { "uuid", "name", "objects" }, { "scripts" }, path))
  {
    return;
  }

  checkUniqueUuid(scene, m_sceneIds, path);
  checkMember(scene, "name", "", path);

  m_objectIds.clear();
  const json& objects = arrayAt(scene, "objects", path);
  for (std::size_t i = 0; i < objects.size(); ++i)
  {
    checkObject(objects[i], itemPath(childPath(path, "objects"), i), 0);
  }

  checkScripts(arrayAt(scene, "scripts", path), childPath(path, "scripts"));
}

void ProjectChecker::checkObject(const json& object, const std::string& path, const std::size_t depth)
{
  if (depth > maxObjectDepth)
  {
    error(path, "objects are nested too deeply");
    return;
  }

  std::vector<std::string> required = { "name", "components", "scripts" };
  std::vector<std::string> optional = { "children" };
  (m_uuidsReplaced ? optional : required).emplace_back("uuid");
  if (!checkMembers(object, required, optional, path))
  {
    return;
  }

  checkUniqueUuid(object, m_objectIds, path);
  checkMember(object, "name", "", path);
  checkComponents(arrayAt(object, "components", path), childPath(path, "components"));
  checkScripts(arrayAt(object, "scripts", path), childPath(path, "scripts"));

  const json& children = arrayAt(object, "children", path);
  for (std::size_t i = 0; i < children.size(); ++i)
  {
    checkObject(children[i], itemPath(childPath(path, "children"), i), depth + 1);
  }
}

void ProjectChecker::checkComponents(const json& components, const std::string& path)
{
  std::set<ComponentType> held;
  for (std::size_t i = 0; i < components.size(); ++i)
  {
    const std::string itemAt = itemPath(path, i);
    const std::string name = componentName(components[i], itemAt);
    if (name.empty())
    {
      continue;
    }

    const ComponentType type = m_componentRegistry->create(name)->getType();
    if (type != ComponentType::script && !held.insert(type).second)
    {
      error(itemAt, "the object already has one of these, so this one is ignored");
    }

    checkComponent(name, components[i], itemAt);
  }
}

std::string ProjectChecker::componentName(const json& component, const std::string& path)
{
  if (!component.is_object() || !component.contains("type") || !component.at("type").is_string())
  {
    error(childPath(path, "type"), "a component is an object with a \"type\" string");
    return {};
  }

  const bool collider = component.at("type") == "Collider";
  const char* key = collider ? "subType" : "type";
  if (!component.contains(key) || !component.at(key).is_string())
  {
    error(childPath(path, key), "missing required key");
    return {};
  }

  const std::string name = component.at(key);
  if (!m_componentRegistry->isRegistered(name))
  {
    const std::string suggestion = projectSchema::suggestKey(name, m_componentRegistry->registeredNames());
    error(childPath(path, key), "unknown component type " + describe(component.at(key))
          + (suggestion.empty() ? "" : " (did you mean '" + suggestion + "'?)"));
    return {};
  }

  warnAboutSlot(name, collider, childPath(path, key));

  return name;
}

void ProjectChecker::warnAboutSlot(const std::string& name, const bool asCollider, const std::string& path)
{
  const bool isColliderName = isCollider(m_componentRegistry->create(name)->serialize());
  if (asCollider == isColliderName)
  {
    return;
  }

  const std::string slots = isColliderName ? "\"type\": \"Collider\", \"subType\": \"" : "\"type\": \"";
  m_problems.push_back({ path, "loads, but is written as " + slots + name + "\"", true });
}

void ProjectChecker::checkComponent(const std::string& name, const json& component, const std::string& path)
{
  if (name == "Script")
  {
    std::set<std::string> classes;
    checkScript(component, path, classes);
    return;
  }

  json sample = m_componentRegistry->create(name)->serialize();
  const auto required = requiredComponentKeys(*m_componentRegistry, name, sample);
  const std::size_t before = m_problems.size();

  for (const auto& key : required)
  {
    if (!component.contains(key))
    {
      error(childPath(path, key), "missing required key");
    }
  }

  for (const auto& key : legacyKeys(name))
  {
    sample[key] = nullptr;
  }

  if (component.at("type") == "Collider")
  {
    sample["subType"] = nullptr;
  }

  projectSchema::checkShape(component, sample, path, m_problems);
  checkUuidFields(component, sample, path);
  if (m_problems.size() != before)
  {
    return;
  }

  // Values of the right type that the engine still refuses, such as an unknown lightType.
  try
  {
    m_componentRegistry->create(name)->loadFromJSON(component);
  }
  catch (const std::exception& e)
  {
    error(path, e.what());
  }
}

// Some loaders ignore text that is no uuid without a word.
void ProjectChecker::checkUuidFields(const json& component, const json& sample, const std::string& path)
{
  for (const auto& [key, value] : sample.items())
  {
    if (!isReferenceField(key) || !component.contains(key))
    {
      continue;
    }

    const json& found = component.at(key);
    if (found.is_string() && found != "" && !uuidOf(found))
    {
      error(childPath(path, key), "not a uuid: " + describe(found));
    }
  }
}

void ProjectChecker::checkScripts(const json& scripts, const std::string& path)
{
  std::set<std::string> classes;
  for (std::size_t i = 0; i < scripts.size(); ++i)
  {
    checkScript(scripts[i], itemPath(path, i), classes);
  }
}

void ProjectChecker::checkScript(const json& script, const std::string& path, std::set<std::string>& classes)
{
  if (!checkMembers(script, { "className" }, { "type", "fields" }, path))
  {
    return;
  }

  if (script.contains("className"))
  {
    const json& className = script.at("className");
    if (!className.is_string() || className == "")
    {
      error(childPath(path, "className"), "expected a class name");
    }
    else if (!classes.insert(className.get<std::string>()).second)
    {
      error(childPath(path, "className"), "the same script twice, so this one is ignored");
    }
  }

  const json& fields = arrayAt(script, "fields", path);
  for (std::size_t i = 0; i < fields.size(); ++i)
  {
    checkScriptField(fields[i], itemPath(childPath(path, "fields"), i));
  }
}

void ProjectChecker::checkScriptField(const json& field, const std::string& path)
{
  if (!checkScriptDescriptor(field, { "name", "type", "value" }, path, "list")
      || !field.contains("type") || !field.contains("value"))
  {
    return;
  }

  checkMember(field, "name", "", path);
  checkScriptValue(field, field.at("value"), childPath(path, "value"));
}

// `deepest` is the most nested kind the place allows: "list", "struct" or "single".
bool ProjectChecker::checkScriptDescriptor(const json& descriptor, const std::vector<std::string>& required,
                                           const std::string& path, const std::string_view deepest)
{
  if (!checkMembers(descriptor, required, { "displayName", "asset", "object", "color", "options", "min", "max",
                                            "tooltip", "header", "hidden", "fields", "element" }, path)
      || !descriptor.contains("type"))
  {
    return false;
  }

  const json& type = descriptor.at("type");
  if (type == "list" && deepest == "list")
  {
    return descriptor.contains("element")
           && checkScriptDescriptor(descriptor.at("element"), { "type" }, childPath(path, "element"), "struct");
  }

  if (type == "struct" && deepest != "single")
  {
    return checkScriptMembers(arrayAt(descriptor, "fields", path), childPath(path, "fields"));
  }

  if (sampleFieldValue(type).is_null())
  {
    error(childPath(path, "type"), "expected float, int, bool, string, vector2, vector3, enum, struct or list");
    return false;
  }

  return true;
}

bool ProjectChecker::checkScriptMembers(const json& members, const std::string& path)
{
  bool valid = true;
  for (std::size_t i = 0; i < members.size(); ++i)
  {
    const auto at = itemPath(path, i);
    valid = checkScriptDescriptor(members[i], { "name", "type" }, at, "single") && valid;
    if (members[i].is_object() && members[i].contains("name") && !members[i].at("name").is_string())
    {
      error(childPath(at, "name"), "expected a string");
    }
  }

  return valid;
}

void ProjectChecker::checkScriptValue(const json& descriptor, const json& value, const std::string& path)
{
  const json& type = descriptor.at("type");
  if (type == "list")
  {
    checkScriptList(descriptor.at("element"), value, path);
  }
  else if (type == "struct")
  {
    checkScriptStruct(descriptor, value, path);
  }
  else if (!type.is_string() || !scriptValueIsNonFinite(type.get<std::string>(), value))
  {
    projectSchema::checkShape(value, sampleFieldValue(type), path, m_problems);
    // checkShape only knows the length of a three-component vector.
    if (type == "vector2" && value.is_array() && value.size() != 2)
    {
      error(path, "expected 2 numbers, got " + std::to_string(value.size()));
    }

    if (type == "int" && isBeyondInt(value))
    {
      error(path, describe(value) + " is beyond the range of an int");
    }
  }
}

void ProjectChecker::checkScriptList(const json& element, const json& value, const std::string& path)
{
  if (!value.is_array())
  {
    error(path, "expected an array");
    return;
  }

  if (value.size() > maxScriptListElements)
  {
    error(path, "a list holds at most " + std::to_string(maxScriptListElements) + " elements");
  }

  for (std::size_t i = 0; i < value.size(); ++i)
  {
    checkScriptValue(element, value[i], itemPath(path, i));
  }
}

void ProjectChecker::checkScriptStruct(const json& descriptor, const json& value, const std::string& path)
{
  const json& members = arrayAt(descriptor, "fields", path);
  std::vector<std::string> names;
  for (const json& member : members)
  {
    const auto name = member.find("name");
    names.push_back(name != member.end() && name->is_string() ? name->get<std::string>() : std::string());
  }

  if (!checkMembers(value, {}, names, path))
  {
    return;
  }

  for (std::size_t i = 0; i < members.size(); ++i)
  {
    if (const auto found = value.find(names[i]); found != value.end())
    {
      checkScriptValue(members[i], *found, childPath(path, names[i]));
    }
  }
}
