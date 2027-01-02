#include "EditCommand.h"
#include "AssetWireType.h"
#include "Replication.h"
#include "ComponentRegistry.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/Component.h"
#include "objects/components/Script.h"
#include "scenes/SceneAsset.h"
#include "scenes/SceneScriptEdits.h"
#include <nlohmann/json.hpp>
#include <Protocol.h>
#include <algorithm>
#include <filesystem>
#include <stdexcept>
#include <unordered_set>
#include <vector>

namespace edits {

namespace {
  // Same key resolution Object::loadFromJSON uses: a Collider serializes as type "Collider" with a
  // "subType" (Box/Sphere), and is registered under that subType; everything else is registered under
  // its own type name.
  std::string registryKeyFromComponentJSON(const nlohmann::json& serialized)
  {
    const std::string type = serialized.at("type").get<std::string>();
    return type == "Collider" ? serialized.value("subType", std::string{}) : type;
  }

  bool matchesDescriptor(const nlohmann::json& serialized, const std::string& registryKey,
                         const std::string& className)
  {
    const std::string type = serialized.at("type").get<std::string>();

    if (type == "Script")
    {
      return registryKey == "Script" && serialized.value("className", std::string{}) == className;
    }

    return registryKeyFromComponentJSON(serialized) == registryKey;
  }

  // A number that is not finite is recorded as null, and the instance keeps a finite one where it is sent back.
  bool readsBackAs(const nlohmann::json& live, const nlohmann::json& recorded)
  {
    if (recorded.is_null())
    {
      return live.is_null() || live.is_number();
    }

    if (recorded.is_array())
    {
      return live.is_array() && std::equal(live.begin(), live.end(), recorded.begin(), recorded.end(), readsBackAs);
    }

    if (recorded.is_object())
    {
      return live.is_object() && live.size() == recorded.size()
             && std::ranges::all_of(recorded.items(), [&live](const auto& item) {
                  return live.contains(item.key()) && readsBackAs(live.at(item.key()), item.value());
                });
    }

    return live == recorded;
  }

  // Exact but for the field values of a script.
  bool matchesRecorded(const nlohmann::json& live, const nlohmann::json& recorded)
  {
    if (live == recorded)
    {
      return true;
    }

    if (recorded.value("type", std::string{}) != "Script" || !recorded.contains("fields") || !live.contains("fields"))
    {
      return false;
    }

    nlohmann::json rest = live;
    rest["fields"] = recorded.at("fields");

    return rest == recorded && readsBackAs(live.at("fields"), recorded.at("fields"));
  }

  // Finds the live component matching a (registryKey, className) descriptor, the same identity a
  // component is addressed by on the wire (Replication.cpp's removeComponent handling matches the same
  // way). Components carry no uuid of their own, so this is the only way to name one.
  std::shared_ptr<Component> findComponent(const std::shared_ptr<Object>& object,
                                           const std::string& registryKey, const std::string& className)
  {
    for (const auto& [type, component] : object->getComponents())
    {
      if (matchesDescriptor(component->serialize(), registryKey, className))
      {
        return component;
      }
    }

    for (const auto& script : object->getScripts())
    {
      if (matchesDescriptor(script->serialize(), registryKey, className))
      {
        return script;
      }
    }

    return nullptr;
  }

  // A fresh, unowned component matching a descriptor - enough to name a slot for buildRemoveComponent, or
  // to loadFromJSON a captured blob into before handing it to buildComponentEdit. Never added to an
  // object; its whole purpose is to be packed.
  std::shared_ptr<Component> buildDescriptorComponent(const ObjectManager& objectManager,
                                                       const std::string& registryKey,
                                                       const std::string& className)
  {
    const auto component = objectManager.getComponentRegistry()->create(registryKey);
    if (!component)
    {
      throw std::runtime_error("EditCommand: registry does not know component type " + registryKey);
    }

    if (const auto script = std::dynamic_pointer_cast<Script>(component))
    {
      script->setClassName(className);
    }

    return component;
  }

  bool parentMatches(const std::shared_ptr<Object>& object, const std::optional<uuids::uuid>& expected)
  {
    const auto parent = object->getParent();

    if (!parent)
    {
      return !expected.has_value();
    }

    return expected.has_value() && parent->getUUID() == expected.value();
  }

  // object's own position among its current siblings (root list when it has no parent) - what a
  // reorderObject's before/after index is validated against, the same way parentMatches validates a
  // reparentObject's before/after parent.
  std::size_t childIndex(const ObjectManager& objectManager, const std::shared_ptr<Object>& object)
  {
    const auto parent = object->getParent();
    const auto& siblings = parent ? parent->getChildren() : objectManager.getObjects();

    for (std::size_t index = 0; index < siblings.size(); ++index)
    {
      if (siblings[index] == object)
      {
        return index;
      }
    }

    return siblings.size();
  }

  // The asset json shape applyAddAsset/EditorApp's addAsset callback both use (see AssetWireType.h for
  // why the type strings live in edits/ rather than Replication.h).
  nlohmann::json buildAddAssetJSON(const uuids::uuid& uuid, const AssetType type, const std::string& path,
                                   const std::string& className, const std::string& body,
                                   const std::string& displayName = {}, const uuids::uuid& skeleton = {})
  {
    nlohmann::json asset;
    asset["assetType"] = assetTypeToWireString(type);
    asset["uuid"] = uuids::to_string(uuid);

    if (!displayName.empty())
    {
      asset["displayName"] = displayName;
    }

    if (!skeleton.is_nil())
    {
      asset["skeleton"] = uuids::to_string(skeleton);
    }

    switch (type)
    {
      case AssetType::Model:
      case AssetType::Texture:
      case AssetType::Audio:
        asset["path"] = path;
        break;
      case AssetType::Terrain:
        // A body is a description (terrain/TerrainAddition.h): a palette replacement carries one.
        asset["path"] = path;
        if (!body.empty())
        {
          asset["body"] = body;
        }
        break;
      case AssetType::Script:
        asset["path"] = path;
        asset["className"] = className;
        break;
      case AssetType::Prefab:
      case AssetType::ParticleEffect:
      case AssetType::PhysicsMaterial:
      case AssetType::Skeleton:
      case AssetType::AnimationClip:
      case AssetType::Ragdoll:
      case AssetType::BlendSpace:
        asset["name"] = path;
        asset["body"] = body;
        break;
      case AssetType::Scene:
        asset["name"] = path;
        if (!body.empty())
        {
          asset["body"] = body;
        }
        break;
      default:
        break;
    }

    return asset;
  }

  // Reads a string field out of a stored JSON blob for a menu label, tolerating a corrupted blob (an
  // unparseable stored before/after/subtree) by falling back rather than throwing - unlike undo()/redo()'s
  // build* calls, describeForMenu runs every frame the menu is open, not just at the moment of undo.
  std::string jsonFieldOr(const std::string& json, const std::string& key, const std::string& fallback)
  {
    try
    {
      return nlohmann::json::parse(json).value(key, fallback);
    }
    catch (const std::exception&)
    {
      return fallback;
    }
  }

  // A live object's current name for a menu label, or fallback when it no longer exists or is unnamed (the same
  // divergence undo's own validation would catch - a label just needs something to show).
  std::string objectNameOr(const ObjectManager& objectManager, const uuids::uuid& uuid,
                           const std::string& fallback)
  {
    const auto object = objectManager.getObjectByUUID(uuid);
    return object && !object->getName().empty() ? object->getName() : fallback;
  }

  // Same display-name derivation as editor/AssetDisplay.h's assetDisplay::name, minus the displayName
  // override, which callers apply - kept local rather than shared because that header pulls in ImGui/theme
  // types this data-library file cannot depend on.
  std::string assetFieldName(const AssetType type, const std::string& path, const std::string& className,
                             const std::string& fallback)
  {
    std::string name;
    switch (type)
    {
      case AssetType::Scene:
      case AssetType::Prefab:
      case AssetType::ParticleEffect:
      case AssetType::PhysicsMaterial: name = path; break;
      case AssetType::Skeleton:
      case AssetType::AnimationClip:
      case AssetType::Ragdoll:
      case AssetType::BlendSpace: name = animationAssetLabel(type, path); break;
      case AssetType::Script: name = className; break;
      case AssetType::Terrain: name = "Terrain " + std::filesystem::path(path).filename().string().substr(0, 8); break;
      default: name = std::filesystem::path(path).filename().string(); break;
    }
    return name.empty() ? fallback : name;
  }

  std::string modelLabel(const AssetRecord* record)
  {
    if (!record)
    {
      return "Model";
    }

    return record->displayName.empty() ? assetFieldName(record->type, record->path, record->className, "Model")
                                       : record->displayName;
  }

  // "Transform", "Script MyScript" - the same (registryKey, className) descriptor findComponent matches
  // components by, worded for a menu label.
  std::string componentLabel(const std::string& registryKey, const std::string& className)
  {
    if (registryKey.empty())
    {
      return "Component";
    }

    return registryKey == "Script" && !className.empty() ? "Script " + className : registryKey;
  }

  // The Transform component's own serialize() blob out of a serialized object node - every object always
  // carries one (Object's constructor adds it), so an empty result here only means a corrupted stored
  // blob, not a real object without a Transform.
  nlohmann::json transformBlobOf(const nlohmann::json& objectNode)
  {
    for (const auto& component : objectNode.value("components", nlohmann::json::array()))
    {
      if (component.value("type", std::string{}) == "Transform")
      {
        return component;
      }
    }

    return nlohmann::json::object();
  }

  std::optional<Validation> checkParentExists(const ObjectManager& objectManager,
                                              const std::optional<uuids::uuid>& parentUUID)
  {
    if (parentUUID && !objectManager.getObjectByUUID(*parentUUID))
    {
      return Validation{ ValidationFailure::targetMissing, *parentUUID };
    }

    return std::nullopt;
  }

  // What removing a subtree root expects: it is there, under the recorded parent.
  Validation checkUnderParent(const ObjectManager& objectManager, const uuids::uuid& objectUUID,
                              const std::optional<uuids::uuid>& parentUUID)
  {
    const auto object = objectManager.getObjectByUUID(objectUUID);
    if (!object)
    {
      return { ValidationFailure::targetMissing, objectUUID };
    }

    if (!parentMatches(object, parentUUID))
    {
      return { ValidationFailure::targetChanged, objectUUID };
    }

    return {};
  }

  // What bringing a recorded subtree back expects: its parent is there and none of its uuids is in use.
  Validation checkRestorable(const ObjectManager& objectManager, const uuids::uuid& objectUUID,
                             const std::optional<uuids::uuid>& parentUUID, const std::string& subtreeJSON)
  {
    if (const auto refusal = checkParentExists(objectManager, parentUUID))
    {
      return *refusal;
    }

    const auto recorded = subtreeUUIDs(nlohmann::json::parse(subtreeJSON));
    if (!recorded)
    {
      return { ValidationFailure::targetChanged, objectUUID };
    }

    for (const auto& uuid : *recorded)
    {
      if (objectManager.getObjectByUUID(uuid))
      {
        return { ValidationFailure::targetChanged, uuid };
      }
    }

    return {};
  }

  // The first object at or under object whose uuid is not in recorded.
  std::optional<uuids::uuid> findUnrecorded(const Object& object, const std::unordered_set<uuids::uuid>& recorded)
  {
    if (!recorded.contains(object.getUUID()))
    {
      return object.getUUID();
    }

    for (const auto& child : object.getChildren())
    {
      if (const auto unrecorded = findUnrecorded(*child, recorded))
      {
        return unrecorded;
      }
    }

    return std::nullopt;
  }

  bool isInside(const std::shared_ptr<Object>& object, const std::shared_ptr<Object>& root)
  {
    for (auto current = object; current; current = current->getParent())
    {
      if (current == root)
      {
        return true;
      }
    }

    return false;
  }

  // The first recorded object that is live somewhere other than under root.
  std::optional<uuids::uuid> findMovedOut(const ObjectManager& objectManager, const std::shared_ptr<Object>& root,
                                          const std::unordered_set<uuids::uuid>& recorded)
  {
    for (const auto& uuid : recorded)
    {
      if (const auto object = objectManager.getObjectByUUID(uuid); object && !isInside(object, root))
      {
        return uuid;
      }
    }

    return std::nullopt;
  }

  // As checkUnderParent, but also refuses when undoing the removal could not restore the scene: the removal would
  // take an object that was not recorded, or a recorded one has moved out and its uuid would still be in use.
  Validation checkRemovableAsRecorded(const ObjectManager& objectManager, const uuids::uuid& objectUUID,
                                      const std::optional<uuids::uuid>& parentUUID, const std::string& subtreeJSON)
  {
    if (const auto validation = checkUnderParent(objectManager, objectUUID, parentUUID); !validation.ok())
    {
      return validation;
    }

    const auto recorded = subtreeUUIDs(nlohmann::json::parse(subtreeJSON));
    if (!recorded)
    {
      return { ValidationFailure::targetChanged, objectUUID };
    }

    const std::unordered_set<uuids::uuid> expected(recorded->begin(), recorded->end());
    const auto root = objectManager.getObjectByUUID(objectUUID);
    if (const auto added = findUnrecorded(*root, expected))
    {
      return { ValidationFailure::targetChanged, *added };
    }

    if (const auto moved = findMovedOut(objectManager, root, expected))
    {
      return { ValidationFailure::targetChanged, *moved };
    }

    return {};
  }

  // nullopt when the scene is the one the command was made against, else the refusal. A different scene
  // cannot hold the script list the command recorded.
  std::optional<Validation> checkSceneTarget(const uuids::uuid& sceneUUID, const SceneAsset* scene)
  {
    if (!scene || scene->getUUID() != sceneUUID)
    {
      return Validation{ ValidationFailure::targetMissing, sceneUUID };
    }

    return std::nullopt;
  }

  std::string sceneScriptLabel(const std::string& className)
  {
    return className.empty() ? std::string("Scene Script") : "Scene Script " + className;
  }

  // A removeObject's undo needs to reclaim its still-live promoted children back under the object it is
  // recreating (see EditCommand.h's isReversible and Replication.h's buildRestoreObject): one entry per
  // direct child recorded on the removed subtree, naming its uuid, the sibling index it held under that
  // object, and its own recorded local Transform - the exact pre-removal values,
  // deleteObjectsMarkedForDeletion's own WorldPlacement rewrite is never seen by undo at all.
  nlohmann::json buildRestoreAdoptList(const nlohmann::json& removedSubtree)
  {
    nlohmann::json adopt = nlohmann::json::array();

    if (!removedSubtree.contains("children"))
    {
      return adopt;
    }

    const auto& children = removedSubtree.at("children");
    for (std::size_t index = 0; index < children.size(); ++index)
    {
      const auto& child = children.at(index);
      adopt.push_back({
        { "object", child.at("uuid") },
        { "index", index },
        { "transform", transformBlobOf(child) }
      });
    }

    return adopt;
  }

  // A scene record is keyed by its name (path) and never carries a display override, so a scene rename
  // reads and writes the path.
  const std::string& renameValueOf(const AssetRecord& record)
  {
    return record.type == AssetType::Scene ? record.path : record.displayName;
  }
}

EditCommand EditCommand::componentEdit(const uuids::uuid& objectUUID, const nlohmann::json& before,
                                       const nlohmann::json& after)
{
  EditCommand command;
  command.m_kind = CommandKind::componentEdit;
  command.m_data = ComponentEditData{
    .objectUUID = objectUUID,
    .registryKey = registryKeyFromComponentJSON(after),
    .className = after.value("className", std::string{}),
    .before = StoredComponent(before),
    .after = StoredComponent(after)
  };
  return command;
}

EditCommand EditCommand::addObject(const uuids::uuid& objectUUID,
                                   const std::optional<uuids::uuid>& parentUUID, std::string name,
                                   const std::size_t siblingIndex)
{
  EditCommand command;
  command.m_kind = CommandKind::addObject;
  command.m_data = AddObjectData{
    .objectUUID = objectUUID,
    .parentUUID = parentUUID,
    .name = std::move(name),
    .siblingIndex = siblingIndex
  };
  return command;
}

EditCommand EditCommand::removeObject(const uuids::uuid& objectUUID,
                                      const std::optional<uuids::uuid>& parentUUID,
                                      const std::size_t siblingIndex, const nlohmann::json& removedSubtree)
{
  EditCommand command;
  command.m_kind = CommandKind::removeObject;
  command.m_data = RemoveObjectData{
    .objectUUID = objectUUID,
    .parentUUID = parentUUID,
    .siblingIndex = siblingIndex,
    .removedSubtreeJSON = removedSubtree.dump()
  };
  return command;
}

EditCommand EditCommand::reparentObject(const uuids::uuid& objectUUID,
                                        const std::optional<uuids::uuid>& beforeParentUUID,
                                        const std::optional<uuids::uuid>& afterParentUUID)
{
  EditCommand command;
  command.m_kind = CommandKind::reparentObject;
  command.m_data = ReparentObjectData{
    .objectUUID = objectUUID,
    .beforeParentUUID = beforeParentUUID,
    .afterParentUUID = afterParentUUID
  };
  return command;
}

EditCommand EditCommand::reorderObject(const uuids::uuid& objectUUID,
                                       const std::optional<uuids::uuid>& beforeParentUUID,
                                       const std::size_t beforeIndex,
                                       const std::optional<uuids::uuid>& afterParentUUID,
                                       const std::size_t afterIndex)
{
  EditCommand command;
  command.m_kind = CommandKind::reorderObject;
  command.m_data = ReorderObjectData{
    .objectUUID = objectUUID,
    .beforeParentUUID = beforeParentUUID,
    .beforeIndex = beforeIndex,
    .afterParentUUID = afterParentUUID,
    .afterIndex = afterIndex
  };
  return command;
}

EditCommand EditCommand::renameObject(const uuids::uuid& objectUUID, std::string beforeName,
                                      std::string afterName)
{
  EditCommand command;
  command.m_kind = CommandKind::renameObject;
  command.m_data = RenameObjectData{
    .objectUUID = objectUUID,
    .beforeName = std::move(beforeName),
    .afterName = std::move(afterName)
  };
  return command;
}

EditCommand EditCommand::addComponent(const uuids::uuid& objectUUID, std::string registryKey,
                                      std::string className, const nlohmann::json* added)
{
  EditCommand command;
  command.m_kind = CommandKind::addComponent;
  command.m_data = AddComponentData{
    .objectUUID = objectUUID,
    .registryKey = std::move(registryKey),
    .className = std::move(className),
    .added = added ? std::optional<StoredComponent>(std::in_place, *added) : std::nullopt
  };
  return command;
}

EditCommand EditCommand::removeComponent(const uuids::uuid& objectUUID, const nlohmann::json& removedComponent)
{
  EditCommand command;
  command.m_kind = CommandKind::removeComponent;
  command.m_data = RemoveComponentData{
    .objectUUID = objectUUID,
    .registryKey = registryKeyFromComponentJSON(removedComponent),
    .className = removedComponent.value("className", std::string{}),
    .removed = StoredComponent(removedComponent)
  };
  return command;
}

EditCommand EditCommand::duplicateObject(const uuids::uuid& sourceUUID, const uuids::uuid& duplicateUUID,
                                         const std::optional<uuids::uuid>& parentUUID,
                                         const std::size_t siblingIndex)
{
  EditCommand command;
  command.m_kind = CommandKind::duplicateObject;
  command.m_data = DuplicateObjectData{
    .sourceUUID = sourceUUID,
    .duplicateUUID = duplicateUUID,
    .parentUUID = parentUUID,
    .siblingIndex = siblingIndex
  };
  return command;
}

EditCommand EditCommand::instantiatePrefab(const uuids::uuid& prefabUUID, const uuids::uuid& instanceUUID,
                                           const std::optional<uuids::uuid>& parentUUID,
                                           const std::size_t siblingIndex, std::string prefabBody)
{
  EditCommand command;
  command.m_kind = CommandKind::instantiatePrefab;
  command.m_data = InstantiatePrefabData{
    .prefabUUID = prefabUUID,
    .instanceUUID = instanceUUID,
    .parentUUID = parentUUID,
    .siblingIndex = siblingIndex,
    .prefabBodyJSON = std::move(prefabBody)
  };
  return command;
}

EditCommand EditCommand::subtreeCommand(const CommandKind kind, const uuids::uuid& objectUUID,
                                        const std::optional<uuids::uuid>& parentUUID,
                                        const std::size_t siblingIndex, const nlohmann::json& subtree)
{
  EditCommand command;
  command.m_kind = kind;
  command.m_data = SubtreeData{
    .objectUUID = objectUUID,
    .parentUUID = parentUUID,
    .siblingIndex = siblingIndex,
    .subtreeJSON = subtree.dump()
  };
  return command;
}

EditCommand EditCommand::pasteObject(const uuids::uuid& objectUUID, const std::optional<uuids::uuid>& parentUUID,
                                     const std::size_t siblingIndex, const nlohmann::json& subtree)
{
  return subtreeCommand(CommandKind::pasteObject, objectUUID, parentUUID, siblingIndex, subtree);
}

EditCommand EditCommand::cutObject(const uuids::uuid& objectUUID, const std::optional<uuids::uuid>& parentUUID,
                                   const std::size_t siblingIndex, const nlohmann::json& subtree)
{
  return subtreeCommand(CommandKind::cutObject, objectUUID, parentUUID, siblingIndex, subtree);
}

bool EditCommand::removesSubtree(const bool forUndo) const
{
  return (m_kind == CommandKind::pasteObject) == forUndo;
}

Validation EditCommand::validateSubtree(const ObjectManager& objectManager, const bool forUndo) const
{
  const auto& data = std::get<SubtreeData>(m_data);

  if (!removesSubtree(forUndo))
  {
    return checkRestorable(objectManager, data.objectUUID, data.parentUUID, data.subtreeJSON);
  }

  if (m_kind == CommandKind::cutObject)
  {
    return checkRemovableAsRecorded(objectManager, data.objectUUID, data.parentUUID, data.subtreeJSON);
  }

  if (!objectManager.getObjectByUUID(data.objectUUID))
  {
    return { ValidationFailure::targetMissing, data.objectUUID };
  }

  return {};
}

nlohmann::json EditCommand::buildSubtreeJSON(const bool forUndo) const
{
  const auto& data = std::get<SubtreeData>(m_data);

  if (removesSubtree(forUndo))
  {
    return replication::buildRemoveSubtree(data.objectUUID);
  }

  return replication::buildRestoreObject(nlohmann::json::parse(data.subtreeJSON),
                                         data.parentUUID ? &*data.parentUUID : nullptr, data.siblingIndex);
}

EditCommand EditCommand::addAsset(const uuids::uuid& assetUUID, const AssetType type, std::string path,
                                  std::string className, std::string body, std::optional<TerrainRestore> terrain,
                                  const uuids::uuid& skeleton, std::string displayName)
{
  if (terrain && terrain->description.uuid != assetUUID)
  {
    throw std::invalid_argument("A terrain restore must name the asset's uuid");
  }

  EditCommand command;
  command.m_kind = CommandKind::addAsset;
  command.m_data = AddAssetData{
    .assetUUID = assetUUID,
    .type = type,
    .path = std::move(path),
    .className = std::move(className),
    .body = std::move(body),
    .terrain = std::move(terrain),
    .skeleton = skeleton,
    .displayName = std::move(displayName)
  };
  return command;
}

EditCommand EditCommand::replaceAsset(const uuids::uuid& assetUUID, const AssetType type,
                                      std::string beforePath, std::string beforeClassName,
                                      std::string beforeBody, std::string afterPath,
                                      std::string afterClassName, std::string afterBody)
{
  EditCommand command;
  command.m_kind = CommandKind::replaceAsset;
  command.m_data = ReplaceAssetData{
    .assetUUID = assetUUID,
    .type = type,
    .beforePath = std::move(beforePath),
    .beforeClassName = std::move(beforeClassName),
    .beforeBody = std::move(beforeBody),
    .afterPath = std::move(afterPath),
    .afterClassName = std::move(afterClassName),
    .afterBody = std::move(afterBody)
  };
  return command;
}

EditCommand EditCommand::renameAsset(const uuids::uuid& assetUUID, std::string beforeDisplayName,
                                     std::string afterDisplayName)
{
  EditCommand command;
  command.m_kind = CommandKind::renameAsset;
  command.m_data = RenameAssetData{
    .assetUUID = assetUUID,
    .beforeDisplayName = std::move(beforeDisplayName),
    .afterDisplayName = std::move(afterDisplayName)
  };
  return command;
}

EditCommand EditCommand::setModelSkeleton(const uuids::uuid& model, const uuids::uuid& beforeSkeleton,
                                          const uuids::uuid& afterSkeleton)
{
  EditCommand command;
  command.m_kind = CommandKind::setModelSkeleton;
  command.m_data = SetModelSkeletonData{
    .assetUUID = model,
    .beforeSkeleton = beforeSkeleton,
    .afterSkeleton = afterSkeleton
  };
  return command;
}

EditCommand EditCommand::removeAsset(const uuids::uuid& assetUUID, const AssetType type, std::string path,
                                     std::string className, std::string body, std::string displayName,
                                     std::optional<TerrainRestore> terrain, const uuids::uuid& skeleton)
{
  if (terrain && terrain->description.uuid != assetUUID)
  {
    throw std::invalid_argument("A terrain restore must name the asset's uuid");
  }

  EditCommand command;
  command.m_kind = CommandKind::removeAsset;
  command.m_data = RemoveAssetData{
    .assetUUID = assetUUID,
    .type = type,
    .path = std::move(path),
    .className = std::move(className),
    .body = std::move(body),
    .displayName = std::move(displayName),
    .terrain = std::move(terrain),
    .skeleton = skeleton
  };
  return command;
}

EditCommand EditCommand::addSceneScript(const uuids::uuid& sceneUUID, std::string className,
                                        const std::size_t index, const nlohmann::json& fields)
{
  EditCommand command;
  command.m_kind = CommandKind::addSceneScript;
  command.m_data = AddSceneScriptData{
    .sceneUUID = sceneUUID,
    .className = std::move(className),
    .index = index,
    .fieldsJSON = fields.dump()
  };
  return command;
}

EditCommand EditCommand::removeSceneScript(const uuids::uuid& sceneUUID, const std::size_t index,
                                           const nlohmann::json& removedScript)
{
  EditCommand command;
  command.m_kind = CommandKind::removeSceneScript;
  command.m_data = RemoveSceneScriptData{
    .sceneUUID = sceneUUID,
    .className = removedScript.value("className", std::string{}),
    .index = index,
    .removedScriptJSON = removedScript.dump()
  };
  return command;
}

EditCommand EditCommand::reorderSceneScript(const uuids::uuid& sceneUUID, std::string className,
                                            const std::size_t beforeIndex, const std::size_t afterIndex)
{
  EditCommand command;
  command.m_kind = CommandKind::reorderSceneScript;
  command.m_data = ReorderSceneScriptData{
    .sceneUUID = sceneUUID,
    .className = std::move(className),
    .beforeIndex = beforeIndex,
    .afterIndex = afterIndex
  };
  return command;
}

EditCommand EditCommand::setSceneScriptFields(const uuids::uuid& sceneUUID, std::string className,
                                              const nlohmann::json& before, const nlohmann::json& after)
{
  EditCommand command;
  command.m_kind = CommandKind::setSceneScriptFields;
  command.m_data = SetSceneScriptFieldsData{
    .sceneUUID = sceneUUID,
    .className = std::move(className),
    .beforeFieldsJSON = before.dump(),
    .afterFieldsJSON = after.dump()
  };
  return command;
}

CommandKind EditCommand::kind() const
{
  return m_kind;
}

bool EditCommand::targetsSceneScripts() const
{
  switch (m_kind)
  {
    case CommandKind::addSceneScript:
    case CommandKind::removeSceneScript:
    case CommandKind::reorderSceneScript:
    case CommandKind::setSceneScriptFields:
      return true;
    default:
      return false;
  }
}

PayloadForm EditCommand::payloadForm() const
{
  switch (m_kind)
  {
    case CommandKind::componentEdit:
    case CommandKind::addAsset:
    case CommandKind::replaceAsset:
    case CommandKind::renameAsset:
    case CommandKind::setModelSkeleton:
    case CommandKind::removeAsset:
      return PayloadForm::networkMessage;
    case CommandKind::terrainStroke:
      return PayloadForm::terrainChunks;
    default:
      return PayloadForm::sceneEdit;
  }
}

bool EditCommand::isReversible() const
{
  // Every kind undoes today - see the header's comment on why this stays a real check.
  return true;
}

std::optional<AssetType> EditCommand::assetType() const
{
  switch (m_kind)
  {
    case CommandKind::addAsset: return std::get<AddAssetData>(m_data).type;
    case CommandKind::replaceAsset: return std::get<ReplaceAssetData>(m_data).type;
    case CommandKind::setModelSkeleton: return AssetType::Model;
    case CommandKind::removeAsset: return std::get<RemoveAssetData>(m_data).type;
    default: return std::nullopt;
  }
}

uuids::uuid EditCommand::primaryUUID() const
{
  switch (m_kind)
  {
    case CommandKind::componentEdit: return std::get<ComponentEditData>(m_data).objectUUID;
    case CommandKind::addObject: return std::get<AddObjectData>(m_data).objectUUID;
    case CommandKind::removeObject: return std::get<RemoveObjectData>(m_data).objectUUID;
    case CommandKind::reparentObject: return std::get<ReparentObjectData>(m_data).objectUUID;
    case CommandKind::reorderObject: return std::get<ReorderObjectData>(m_data).objectUUID;
    case CommandKind::renameObject: return std::get<RenameObjectData>(m_data).objectUUID;
    case CommandKind::addComponent: return std::get<AddComponentData>(m_data).objectUUID;
    case CommandKind::removeComponent: return std::get<RemoveComponentData>(m_data).objectUUID;
    case CommandKind::duplicateObject: return std::get<DuplicateObjectData>(m_data).duplicateUUID;
    case CommandKind::instantiatePrefab: return std::get<InstantiatePrefabData>(m_data).instanceUUID;
    case CommandKind::pasteObject:
    case CommandKind::cutObject: return std::get<SubtreeData>(m_data).objectUUID;
    case CommandKind::addAsset: return std::get<AddAssetData>(m_data).assetUUID;
    case CommandKind::replaceAsset: return std::get<ReplaceAssetData>(m_data).assetUUID;
    case CommandKind::renameAsset: return std::get<RenameAssetData>(m_data).assetUUID;
    case CommandKind::setModelSkeleton: return std::get<SetModelSkeletonData>(m_data).assetUUID;
    case CommandKind::removeAsset: return std::get<RemoveAssetData>(m_data).assetUUID;
    case CommandKind::addSceneScript: return std::get<AddSceneScriptData>(m_data).sceneUUID;
    case CommandKind::removeSceneScript: return std::get<RemoveSceneScriptData>(m_data).sceneUUID;
    case CommandKind::reorderSceneScript: return std::get<ReorderSceneScriptData>(m_data).sceneUUID;
    case CommandKind::setSceneScriptFields: return std::get<SetSceneScriptFieldsData>(m_data).sceneUUID;
    case CommandKind::terrainStroke: return std::get<TerrainStrokeData>(m_data).terrainUUID;
  }

  throw std::logic_error("EditCommand: unhandled kind");
}

std::string EditCommand::describeForMenu(const ObjectManager& objectManager,
                                         const AssetRegistry* assetRegistry) const
{
  switch (m_kind)
  {
    case CommandKind::componentEdit:
    {
      const auto& data = std::get<ComponentEditData>(m_data);
      return "Edit " + componentLabel(data.registryKey, data.className);
    }
    case CommandKind::addObject:
    {
      const auto& data = std::get<AddObjectData>(m_data);
      return "Add " + (data.name.empty() ? std::string("Object") : data.name);
    }
    case CommandKind::removeObject:
    {
      const auto& data = std::get<RemoveObjectData>(m_data);
      const auto name = jsonFieldOr(data.removedSubtreeJSON, "name", "Object");
      return "Delete " + (name.empty() ? std::string("Object") : name);
    }
    case CommandKind::reparentObject:
    {
      const auto& data = std::get<ReparentObjectData>(m_data);
      return "Move " + objectNameOr(objectManager, data.objectUUID, "Object");
    }
    case CommandKind::reorderObject:
    {
      const auto& data = std::get<ReorderObjectData>(m_data);
      return "Reorder " + objectNameOr(objectManager, data.objectUUID, "Object");
    }
    case CommandKind::renameObject:
    {
      const auto& data = std::get<RenameObjectData>(m_data);
      return "Rename " + (data.afterName.empty() ? std::string("Object") : data.afterName);
    }
    case CommandKind::addComponent:
    {
      const auto& data = std::get<AddComponentData>(m_data);
      return "Add " + componentLabel(data.registryKey, data.className);
    }
    case CommandKind::removeComponent:
    {
      const auto& data = std::get<RemoveComponentData>(m_data);
      return "Remove " + componentLabel(data.registryKey, data.className);
    }
    case CommandKind::duplicateObject:
    {
      const auto& data = std::get<DuplicateObjectData>(m_data);
      return "Duplicate " + objectNameOr(objectManager, data.sourceUUID, "Object");
    }
    case CommandKind::instantiatePrefab:
    {
      const auto& data = std::get<InstantiatePrefabData>(m_data);
      const auto* record = assetRegistry ? assetRegistry->getByUUID(data.prefabUUID) : nullptr;
      return "Instantiate "
        + (record ? assetFieldName(record->type, record->path, record->className, "Prefab") : std::string("Prefab"));
    }
    case CommandKind::pasteObject:
    case CommandKind::cutObject:
    {
      const auto name = jsonFieldOr(std::get<SubtreeData>(m_data).subtreeJSON, "name", "Object");
      return std::string(m_kind == CommandKind::pasteObject ? "Paste " : "Cut ")
        + (name.empty() ? std::string("Object") : name);
    }
    case CommandKind::addAsset:
    {
      const auto& data = std::get<AddAssetData>(m_data);
      // The record's name where it is registered, since it may have been renamed after the add. A terrain keeps its
      // id, which is also what its delete entry says.
      const auto* record = assetRegistry ? assetRegistry->getByUUID(data.assetUUID) : nullptr;
      const auto& displayName = record ? record->displayName : data.displayName;
      return "Add Asset " + (displayName.empty() || data.type == AssetType::Terrain
                               ? assetFieldName(data.type, data.path, data.className, "Asset")
                               : displayName);
    }
    case CommandKind::replaceAsset:
    {
      const auto& data = std::get<ReplaceAssetData>(m_data);
      return "Replace Asset " + assetFieldName(data.type, data.afterPath, data.afterClassName, "Asset");
    }
    case CommandKind::renameAsset:
    {
      const auto& data = std::get<RenameAssetData>(m_data);
      return "Rename Asset " + (data.afterDisplayName.empty() ? std::string("Asset") : data.afterDisplayName);
    }
    case CommandKind::setModelSkeleton:
    {
      const auto* record = assetRegistry ? assetRegistry->getByUUID(primaryUUID()) : nullptr;
      return "Set Skeleton of " + modelLabel(record);
    }
    case CommandKind::removeAsset:
    {
      const auto& data = std::get<RemoveAssetData>(m_data);
      return "Delete Asset " + assetFieldName(data.type, data.path, data.className, "Asset");
    }
    case CommandKind::addSceneScript:
      return "Add " + sceneScriptLabel(std::get<AddSceneScriptData>(m_data).className);
    case CommandKind::removeSceneScript:
      return "Remove " + sceneScriptLabel(std::get<RemoveSceneScriptData>(m_data).className);
    case CommandKind::reorderSceneScript:
      return "Reorder " + sceneScriptLabel(std::get<ReorderSceneScriptData>(m_data).className);
    case CommandKind::setSceneScriptFields:
      return "Edit " + sceneScriptLabel(std::get<SetSceneScriptFieldsData>(m_data).className);
    case CommandKind::terrainStroke:
      return terrainStrokeLabel();
  }

  throw std::logic_error("EditCommand::describeForMenu: unhandled kind");
}

Validation EditCommand::validateModelSkeleton(const AssetRegistry* assetRegistry, const uuids::uuid& model,
                                              const uuids::uuid& current, const uuids::uuid& restored)
{
  const auto* record = assetRegistry ? assetRegistry->getByUUID(model) : nullptr;
  if (!record)
  {
    return { ValidationFailure::targetMissing, model };
  }

  if (record->skeleton != current)
  {
    return { ValidationFailure::targetChanged, model };
  }

  if (!restored.is_nil() && !assetRegistry->getByUUIDOfType(restored, AssetType::Skeleton))
  {
    return { ValidationFailure::targetMissing, restored };
  }

  return {};
}

Validation EditCommand::validateSceneScriptUndo(const SceneAsset* scene) const
{
  switch (m_kind)
  {
    case CommandKind::addSceneScript:
    {
      const auto& data = std::get<AddSceneScriptData>(m_data);
      if (const auto refusal = checkSceneTarget(data.sceneUUID, scene))
      {
        return *refusal;
      }

      if (!scene->findScript(data.className))
      {
        return { ValidationFailure::targetMissing, data.sceneUUID };
      }

      return {};
    }
    case CommandKind::removeSceneScript:
    {
      const auto& data = std::get<RemoveSceneScriptData>(m_data);
      if (const auto refusal = checkSceneTarget(data.sceneUUID, scene))
      {
        return *refusal;
      }

      if (scene->findScript(data.className))
      {
        return { ValidationFailure::targetChanged, data.sceneUUID };
      }

      return {};
    }
    case CommandKind::reorderSceneScript:
    {
      const auto& data = std::get<ReorderSceneScriptData>(m_data);
      if (const auto refusal = checkSceneTarget(data.sceneUUID, scene))
      {
        return *refusal;
      }

      const auto index = replication::sceneScriptIndex(*scene, data.className);
      if (!index.has_value())
      {
        return { ValidationFailure::targetMissing, data.sceneUUID };
      }

      if (index.value() != data.afterIndex)
      {
        return { ValidationFailure::targetChanged, data.sceneUUID };
      }

      return {};
    }
    case CommandKind::setSceneScriptFields:
    {
      const auto& data = std::get<SetSceneScriptFieldsData>(m_data);
      if (const auto refusal = checkSceneTarget(data.sceneUUID, scene))
      {
        return *refusal;
      }

      const auto script = scene->findScript(data.className);
      if (!script)
      {
        return { ValidationFailure::targetMissing, data.sceneUUID };
      }

      if (!readsBackAs(script->getFields(), nlohmann::json::parse(data.afterFieldsJSON)))
      {
        return { ValidationFailure::targetChanged, data.sceneUUID };
      }

      return {};
    }
    default:
      return { ValidationFailure::notUndoable, primaryUUID() };
  }
}

Validation EditCommand::validateSceneScriptRedo(const SceneAsset* scene) const
{
  switch (m_kind)
  {
    case CommandKind::addSceneScript:
    {
      const auto& data = std::get<AddSceneScriptData>(m_data);
      if (const auto refusal = checkSceneTarget(data.sceneUUID, scene))
      {
        return *refusal;
      }

      if (scene->findScript(data.className))
      {
        return { ValidationFailure::targetChanged, data.sceneUUID };
      }

      return {};
    }
    case CommandKind::removeSceneScript:
    {
      const auto& data = std::get<RemoveSceneScriptData>(m_data);
      if (const auto refusal = checkSceneTarget(data.sceneUUID, scene))
      {
        return *refusal;
      }

      if (!scene->findScript(data.className))
      {
        return { ValidationFailure::targetMissing, data.sceneUUID };
      }

      return {};
    }
    case CommandKind::reorderSceneScript:
    {
      const auto& data = std::get<ReorderSceneScriptData>(m_data);
      if (const auto refusal = checkSceneTarget(data.sceneUUID, scene))
      {
        return *refusal;
      }

      const auto index = replication::sceneScriptIndex(*scene, data.className);
      if (!index.has_value())
      {
        return { ValidationFailure::targetMissing, data.sceneUUID };
      }

      if (index.value() != data.beforeIndex)
      {
        return { ValidationFailure::targetChanged, data.sceneUUID };
      }

      return {};
    }
    case CommandKind::setSceneScriptFields:
    {
      const auto& data = std::get<SetSceneScriptFieldsData>(m_data);
      if (const auto refusal = checkSceneTarget(data.sceneUUID, scene))
      {
        return *refusal;
      }

      const auto script = scene->findScript(data.className);
      if (!script)
      {
        return { ValidationFailure::targetMissing, data.sceneUUID };
      }

      if (!readsBackAs(script->getFields(), nlohmann::json::parse(data.beforeFieldsJSON)))
      {
        return { ValidationFailure::targetChanged, data.sceneUUID };
      }

      return {};
    }
    default:
      return { ValidationFailure::notUndoable, primaryUUID() };
  }
}

nlohmann::json EditCommand::buildSceneScriptUndoJSON() const
{
  switch (m_kind)
  {
    case CommandKind::addSceneScript:
    {
      const auto& data = std::get<AddSceneScriptData>(m_data);
      return replication::buildRemoveSceneScript(data.className);
    }
    case CommandKind::removeSceneScript:
    {
      const auto& data = std::get<RemoveSceneScriptData>(m_data);
      const auto fields = nlohmann::json::parse(data.removedScriptJSON).value("fields", nlohmann::json::array());
      return replication::buildAddSceneScript(data.className, data.index, &fields);
    }
    case CommandKind::reorderSceneScript:
    {
      const auto& data = std::get<ReorderSceneScriptData>(m_data);
      return replication::buildReorderSceneScript(data.className, data.beforeIndex);
    }
    case CommandKind::setSceneScriptFields:
    {
      const auto& data = std::get<SetSceneScriptFieldsData>(m_data);
      return replication::buildSetSceneScriptFields(data.className, nlohmann::json::parse(data.beforeFieldsJSON));
    }
    default:
      throw std::logic_error("EditCommand::buildSceneScriptUndoJSON: not a scene script command");
  }
}

nlohmann::json EditCommand::buildSceneScriptRedoJSON() const
{
  switch (m_kind)
  {
    case CommandKind::addSceneScript:
    {
      const auto& data = std::get<AddSceneScriptData>(m_data);
      const auto fields = nlohmann::json::parse(data.fieldsJSON);
      return replication::buildAddSceneScript(data.className, data.index, fields.is_array() ? &fields : nullptr);
    }
    case CommandKind::removeSceneScript:
    {
      const auto& data = std::get<RemoveSceneScriptData>(m_data);
      return replication::buildRemoveSceneScript(data.className);
    }
    case CommandKind::reorderSceneScript:
    {
      const auto& data = std::get<ReorderSceneScriptData>(m_data);
      return replication::buildReorderSceneScript(data.className, data.afterIndex);
    }
    case CommandKind::setSceneScriptFields:
    {
      const auto& data = std::get<SetSceneScriptFieldsData>(m_data);
      return replication::buildSetSceneScriptFields(data.className, nlohmann::json::parse(data.afterFieldsJSON));
    }
    default:
      throw std::logic_error("EditCommand::buildSceneScriptRedoJSON: not a scene script command");
  }
}

Validation EditCommand::validateForUndo(const ObjectManager& objectManager,
                                        const AssetRegistry* assetRegistry,
                                        const SceneAsset* scene,
                                        const terrain::TerrainStore* terrains) const
{
  if (!isReversible())
  {
    return { ValidationFailure::notUndoable, primaryUUID() };
  }

  switch (m_kind)
  {
    case CommandKind::componentEdit:
    {
      const auto& data = std::get<ComponentEditData>(m_data);

      const auto object = objectManager.getObjectByUUID(data.objectUUID);
      if (!object)
      {
        return { ValidationFailure::targetMissing, data.objectUUID };
      }

      const auto component = findComponent(object, data.registryKey, data.className);
      if (!component)
      {
        return { ValidationFailure::targetMissing, data.objectUUID };
      }

      if (!matchesRecorded(component->serialize(), data.after.json()))
      {
        return { ValidationFailure::targetChanged, data.objectUUID };
      }

      return {};
    }
    case CommandKind::addObject:
    {
      const auto& data = std::get<AddObjectData>(m_data);

      if (!objectManager.getObjectByUUID(data.objectUUID))
      {
        return { ValidationFailure::targetMissing, data.objectUUID };
      }

      return {};
    }
    case CommandKind::removeObject:
    {
      const auto& data = std::get<RemoveObjectData>(m_data);

      // "after" a removal is: the object absent, its recorded parent (if any) still there, and every
      // direct child this command recorded still living under that same parent -
      // deleteObjectsMarkedForDeletion promotes them there, so that is exactly what undo is about to
      // reclaim back under the object it recreates.
      if (objectManager.getObjectByUUID(data.objectUUID))
      {
        return { ValidationFailure::targetChanged, data.objectUUID };
      }

      if (const auto refusal = checkParentExists(objectManager, data.parentUUID))
      {
        return *refusal;
      }

      const auto removedSubtree = nlohmann::json::parse(data.removedSubtreeJSON);
      if (removedSubtree.contains("children"))
      {
        for (const auto& child : removedSubtree.at("children"))
        {
          const auto childUUID = uuids::uuid::from_string(std::string(child.at("uuid")));
          if (!childUUID.has_value())
          {
            return { ValidationFailure::targetChanged, data.objectUUID };
          }

          const auto liveChild = objectManager.getObjectByUUID(childUUID.value());
          if (!liveChild)
          {
            return { ValidationFailure::targetMissing, childUUID.value() };
          }

          if (!parentMatches(liveChild, data.parentUUID))
          {
            return { ValidationFailure::targetChanged, childUUID.value() };
          }
        }
      }

      return {};
    }
    case CommandKind::reparentObject:
    {
      const auto& data = std::get<ReparentObjectData>(m_data);

      const auto object = objectManager.getObjectByUUID(data.objectUUID);
      if (!object)
      {
        return { ValidationFailure::targetMissing, data.objectUUID };
      }

      if (!parentMatches(object, data.afterParentUUID))
      {
        return { ValidationFailure::targetChanged, data.objectUUID };
      }

      return {};
    }
    case CommandKind::reorderObject:
    {
      const auto& data = std::get<ReorderObjectData>(m_data);

      const auto object = objectManager.getObjectByUUID(data.objectUUID);
      if (!object)
      {
        return { ValidationFailure::targetMissing, data.objectUUID };
      }

      if (!parentMatches(object, data.afterParentUUID)
          || childIndex(objectManager, object) != data.afterIndex)
      {
        return { ValidationFailure::targetChanged, data.objectUUID };
      }

      return {};
    }
    case CommandKind::renameObject:
    {
      const auto& data = std::get<RenameObjectData>(m_data);

      const auto object = objectManager.getObjectByUUID(data.objectUUID);
      if (!object)
      {
        return { ValidationFailure::targetMissing, data.objectUUID };
      }

      if (object->getName() != data.afterName)
      {
        return { ValidationFailure::targetChanged, data.objectUUID };
      }

      return {};
    }
    case CommandKind::addComponent:
    {
      const auto& data = std::get<AddComponentData>(m_data);

      const auto object = objectManager.getObjectByUUID(data.objectUUID);
      if (!object)
      {
        return { ValidationFailure::targetMissing, data.objectUUID };
      }

      if (!findComponent(object, data.registryKey, data.className))
      {
        return { ValidationFailure::targetMissing, data.objectUUID };
      }

      return {};
    }
    case CommandKind::removeComponent:
    {
      const auto& data = std::get<RemoveComponentData>(m_data);

      const auto object = objectManager.getObjectByUUID(data.objectUUID);
      if (!object)
      {
        return { ValidationFailure::targetMissing, data.objectUUID };
      }

      // "after" a removal is absence; a component already sitting in that slot is a divergence (someone
      // else re-added one), not the thing this undo can safely reverse.
      if (findComponent(object, data.registryKey, data.className))
      {
        return { ValidationFailure::targetChanged, data.objectUUID };
      }

      return {};
    }
    case CommandKind::duplicateObject:
    {
      const auto& data = std::get<DuplicateObjectData>(m_data);

      if (!objectManager.getObjectByUUID(data.duplicateUUID))
      {
        return { ValidationFailure::targetMissing, data.duplicateUUID };
      }

      return {};
    }
    case CommandKind::instantiatePrefab:
    {
      const auto& data = std::get<InstantiatePrefabData>(m_data);

      if (!objectManager.getObjectByUUID(data.instanceUUID))
      {
        return { ValidationFailure::targetMissing, data.instanceUUID };
      }

      return {};
    }
    case CommandKind::pasteObject:
    case CommandKind::cutObject:
      return validateSubtree(objectManager, true);
    case CommandKind::addAsset:
    {
      const auto& data = std::get<AddAssetData>(m_data);

      if (!assetRegistry || !assetRegistry->getByUUID(data.assetUUID))
      {
        return { ValidationFailure::targetMissing, data.assetUUID };
      }

      // The server refuses to remove the scene it has loaded.
      if (data.type == AssetType::Scene && scene && scene->getUUID() == data.assetUUID)
      {
        return { ValidationFailure::targetActive, data.assetUUID };
      }

      return {};
    }
    case CommandKind::replaceAsset:
    {
      const auto& data = std::get<ReplaceAssetData>(m_data);

      const auto* record = assetRegistry ? assetRegistry->getByUUID(data.assetUUID) : nullptr;
      if (!record)
      {
        return { ValidationFailure::targetMissing, data.assetUUID };
      }

      if (data.type == AssetType::Terrain)
      {
        return record->path == data.afterPath ? validateTerrainPalette(data.assetUUID, data.afterBody, terrains)
                                              : Validation{ ValidationFailure::targetChanged, data.assetUUID };
      }

      if (record->path != data.afterPath || record->className != data.afterClassName
          || record->body != data.afterBody)
      {
        return { ValidationFailure::targetChanged, data.assetUUID };
      }

      return {};
    }
    case CommandKind::renameAsset:
    {
      const auto& data = std::get<RenameAssetData>(m_data);

      const auto* record = assetRegistry ? assetRegistry->getByUUID(data.assetUUID) : nullptr;
      if (!record)
      {
        return { ValidationFailure::targetMissing, data.assetUUID };
      }

      if (renameValueOf(*record) != data.afterDisplayName)
      {
        return { ValidationFailure::targetChanged, data.assetUUID };
      }

      return {};
    }
    case CommandKind::setModelSkeleton:
    {
      const auto& data = std::get<SetModelSkeletonData>(m_data);
      return validateModelSkeleton(assetRegistry, data.assetUUID, data.afterSkeleton, data.beforeSkeleton);
    }
    case CommandKind::removeAsset:
    {
      const auto& data = std::get<RemoveAssetData>(m_data);

      // "after" a removal is absence; anything currently registered under this uuid is a divergence
      // (someone else re-added it since), not the thing this undo can safely reverse.
      if (assetRegistry && assetRegistry->getByUUID(data.assetUUID))
      {
        return { ValidationFailure::targetChanged, data.assetUUID };
      }

      return data.terrain ? validateTerrainReAdd(data.assetUUID, terrains) : Validation{};
    }
    case CommandKind::addSceneScript:
    case CommandKind::removeSceneScript:
    case CommandKind::reorderSceneScript:
    case CommandKind::setSceneScriptFields:
      return validateSceneScriptUndo(scene);
    case CommandKind::terrainStroke:
      return validateTerrainStroke(terrains, true);
    default:
      return { ValidationFailure::notUndoable, primaryUUID() };
  }
}

Validation EditCommand::validateForRedo(const ObjectManager& objectManager,
                                        const AssetRegistry* assetRegistry,
                                        const SceneAsset* scene,
                                        const terrain::TerrainStore* terrains) const
{
  if (!isReversible())
  {
    return { ValidationFailure::notUndoable, primaryUUID() };
  }

  switch (m_kind)
  {
    case CommandKind::componentEdit:
    {
      const auto& data = std::get<ComponentEditData>(m_data);

      const auto object = objectManager.getObjectByUUID(data.objectUUID);
      if (!object)
      {
        return { ValidationFailure::targetMissing, data.objectUUID };
      }

      const auto component = findComponent(object, data.registryKey, data.className);
      if (!component)
      {
        return { ValidationFailure::targetMissing, data.objectUUID };
      }

      if (!matchesRecorded(component->serialize(), data.before.json()))
      {
        return { ValidationFailure::targetChanged, data.objectUUID };
      }

      return {};
    }
    case CommandKind::addObject:
    {
      const auto& data = std::get<AddObjectData>(m_data);

      // "before" an addition is that its parent (if any) is there to add under; the object itself is not
      // expected to exist yet (redo re-sends the op under the same uuid - see buildRedoJSON).
      if (data.parentUUID && !objectManager.getObjectByUUID(*data.parentUUID))
      {
        return { ValidationFailure::targetMissing, *data.parentUUID };
      }

      return {};
    }
    case CommandKind::removeObject:
    {
      const auto& data = std::get<RemoveObjectData>(m_data);

      // "before" a removal is the object sitting there under the recorded parent - what redo (an ordinary
      // removeObject) is about to remove again.
      return checkUnderParent(objectManager, data.objectUUID, data.parentUUID);
    }
    case CommandKind::reparentObject:
    {
      const auto& data = std::get<ReparentObjectData>(m_data);

      const auto object = objectManager.getObjectByUUID(data.objectUUID);
      if (!object)
      {
        return { ValidationFailure::targetMissing, data.objectUUID };
      }

      if (!parentMatches(object, data.beforeParentUUID))
      {
        return { ValidationFailure::targetChanged, data.objectUUID };
      }

      return {};
    }
    case CommandKind::reorderObject:
    {
      const auto& data = std::get<ReorderObjectData>(m_data);

      const auto object = objectManager.getObjectByUUID(data.objectUUID);
      if (!object)
      {
        return { ValidationFailure::targetMissing, data.objectUUID };
      }

      if (!parentMatches(object, data.beforeParentUUID)
          || childIndex(objectManager, object) != data.beforeIndex)
      {
        return { ValidationFailure::targetChanged, data.objectUUID };
      }

      return {};
    }
    case CommandKind::renameObject:
    {
      const auto& data = std::get<RenameObjectData>(m_data);

      const auto object = objectManager.getObjectByUUID(data.objectUUID);
      if (!object)
      {
        return { ValidationFailure::targetMissing, data.objectUUID };
      }

      if (object->getName() != data.beforeName)
      {
        return { ValidationFailure::targetChanged, data.objectUUID };
      }

      return {};
    }
    case CommandKind::addComponent:
    {
      const auto& data = std::get<AddComponentData>(m_data);

      const auto object = objectManager.getObjectByUUID(data.objectUUID);
      if (!object)
      {
        return { ValidationFailure::targetMissing, data.objectUUID };
      }

      if (findComponent(object, data.registryKey, data.className))
      {
        return { ValidationFailure::targetChanged, data.objectUUID };
      }

      return {};
    }
    case CommandKind::removeComponent:
    {
      const auto& data = std::get<RemoveComponentData>(m_data);

      const auto object = objectManager.getObjectByUUID(data.objectUUID);
      if (!object)
      {
        return { ValidationFailure::targetMissing, data.objectUUID };
      }

      // "before" a removal is the component sitting there with exactly the data this command captured -
      // what redo is about to remove again.
      const auto component = findComponent(object, data.registryKey, data.className);
      if (!component)
      {
        return { ValidationFailure::targetMissing, data.objectUUID };
      }

      if (!matchesRecorded(component->serialize(), data.removed.json()))
      {
        return { ValidationFailure::targetChanged, data.objectUUID };
      }

      return {};
    }
    case CommandKind::duplicateObject:
    {
      const auto& data = std::get<DuplicateObjectData>(m_data);

      // "before" is the source still there to re-duplicate and the duplicate's uuid free again.
      if (!objectManager.getObjectByUUID(data.sourceUUID))
      {
        return { ValidationFailure::targetMissing, data.sourceUUID };
      }

      if (objectManager.getObjectByUUID(data.duplicateUUID))
      {
        return { ValidationFailure::targetChanged, data.duplicateUUID };
      }

      return {};
    }
    case CommandKind::instantiatePrefab:
    {
      const auto& data = std::get<InstantiatePrefabData>(m_data);

      const auto* prefab = assetRegistry ? assetRegistry->getByUUIDOfType(data.prefabUUID, AssetType::Prefab)
                                         : nullptr;
      if (!prefab)
      {
        return { ValidationFailure::targetMissing, data.prefabUUID };
      }

      // AssetRegistry lets a prefab body be replaced in place (a re-save over the same uuid): redoing
      // from whatever the registry holds now, without this check, would silently instantiate a body the
      // user never actually duplicated/instantiated from.
      if (prefab->body != data.prefabBodyJSON)
      {
        return { ValidationFailure::targetChanged, data.prefabUUID };
      }

      if (data.parentUUID && !objectManager.getObjectByUUID(*data.parentUUID))
      {
        return { ValidationFailure::targetMissing, *data.parentUUID };
      }

      if (objectManager.getObjectByUUID(data.instanceUUID))
      {
        return { ValidationFailure::targetChanged, data.instanceUUID };
      }

      return {};
    }
    case CommandKind::pasteObject:
    case CommandKind::cutObject:
      return validateSubtree(objectManager, false);
    case CommandKind::addAsset:
    {
      const auto& data = std::get<AddAssetData>(m_data);

      if (assetRegistry && assetRegistry->getByUUID(data.assetUUID))
      {
        return { ValidationFailure::targetChanged, data.assetUUID };
      }

      if (!data.skeleton.is_nil() &&
          !(assetRegistry && assetRegistry->getByUUIDOfType(data.skeleton, AssetType::Skeleton)))
      {
        return { ValidationFailure::targetMissing, data.skeleton };
      }

      return data.terrain ? validateTerrainReAdd(data.assetUUID, terrains) : Validation{};
    }
    case CommandKind::replaceAsset:
    {
      const auto& data = std::get<ReplaceAssetData>(m_data);

      const auto* record = assetRegistry ? assetRegistry->getByUUID(data.assetUUID) : nullptr;
      if (!record)
      {
        return { ValidationFailure::targetMissing, data.assetUUID };
      }

      if (data.type == AssetType::Terrain)
      {
        return record->path == data.beforePath ? validateTerrainPalette(data.assetUUID, data.beforeBody, terrains)
                                               : Validation{ ValidationFailure::targetChanged, data.assetUUID };
      }

      if (record->path != data.beforePath || record->className != data.beforeClassName
          || record->body != data.beforeBody)
      {
        return { ValidationFailure::targetChanged, data.assetUUID };
      }

      return {};
    }
    case CommandKind::renameAsset:
    {
      const auto& data = std::get<RenameAssetData>(m_data);

      const auto* record = assetRegistry ? assetRegistry->getByUUID(data.assetUUID) : nullptr;
      if (!record)
      {
        return { ValidationFailure::targetMissing, data.assetUUID };
      }

      if (renameValueOf(*record) != data.beforeDisplayName)
      {
        return { ValidationFailure::targetChanged, data.assetUUID };
      }

      return {};
    }
    case CommandKind::setModelSkeleton:
    {
      const auto& data = std::get<SetModelSkeletonData>(m_data);
      return validateModelSkeleton(assetRegistry, data.assetUUID, data.beforeSkeleton, data.afterSkeleton);
    }
    case CommandKind::removeAsset:
    {
      const auto& data = std::get<RemoveAssetData>(m_data);

      const auto* record = assetRegistry ? assetRegistry->getByUUID(data.assetUUID) : nullptr;
      if (!record)
      {
        return { ValidationFailure::targetMissing, data.assetUUID };
      }

      // A scene's registry record has no body; the recorded one is the scene itself.
      const bool bodyMatches = data.type == AssetType::Scene || record->body == data.body;
      if (record->type != data.type || record->path != data.path || record->className != data.className
          || !bodyMatches || record->displayName != data.displayName || record->skeleton != data.skeleton)
      {
        return { ValidationFailure::targetChanged, data.assetUUID };
      }

      if (data.type == AssetType::Scene && scene && scene->getUUID() == data.assetUUID)
      {
        return { ValidationFailure::targetActive, data.assetUUID };
      }

      return {};
    }
    case CommandKind::addSceneScript:
    case CommandKind::removeSceneScript:
    case CommandKind::reorderSceneScript:
    case CommandKind::setSceneScriptFields:
      return validateSceneScriptRedo(scene);
    case CommandKind::terrainStroke:
      return validateTerrainStroke(terrains, false);
    default:
      return { ValidationFailure::notUndoable, primaryUUID() };
  }
}

nlohmann::json EditCommand::buildUndoJSON(const ObjectManager& objectManager) const
{
  switch (m_kind)
  {
    case CommandKind::addObject:
    {
      const auto& data = std::get<AddObjectData>(m_data);
      return replication::buildRemoveObject(data.objectUUID);
    }
    case CommandKind::removeObject:
    {
      // Recreate the removed object from its recorded subtree, then reclaim its direct children (still
      // live, promoted to its parent by deleteObjectsMarkedForDeletion) back under it via "adopt" - see
      // Replication.h's buildRestoreObject. The body's own "children" would otherwise collide with those
      // already-live uuids, so it goes in empty; the adopt list is what actually restores them.
      const auto& data = std::get<RemoveObjectData>(m_data);
      auto body = nlohmann::json::parse(data.removedSubtreeJSON);
      const auto adopt = buildRestoreAdoptList(body);
      body["children"] = nlohmann::json::array();

      return data.parentUUID
        ? replication::buildRestoreObject(body, &*data.parentUUID, data.siblingIndex, &adopt)
        : replication::buildRestoreObject(body, nullptr, data.siblingIndex, &adopt);
    }
    case CommandKind::reparentObject:
    {
      const auto& data = std::get<ReparentObjectData>(m_data);
      return data.beforeParentUUID
        ? replication::buildReparentObject(data.objectUUID, &*data.beforeParentUUID)
        : replication::buildReparentObject(data.objectUUID);
    }
    case CommandKind::reorderObject:
    {
      const auto& data = std::get<ReorderObjectData>(m_data);
      return replication::buildReorderObject(data.objectUUID,
                                             data.beforeParentUUID ? &*data.beforeParentUUID : nullptr,
                                             data.beforeIndex);
    }
    case CommandKind::renameObject:
    {
      const auto& data = std::get<RenameObjectData>(m_data);
      return replication::buildRenameObject(data.objectUUID, data.beforeName);
    }
    case CommandKind::addComponent:
    {
      const auto& data = std::get<AddComponentData>(m_data);
      const auto descriptor = buildDescriptorComponent(objectManager, data.registryKey, data.className);
      return replication::buildRemoveComponent(data.objectUUID, descriptor);
    }
    case CommandKind::removeComponent:
    {
      const auto& data = std::get<RemoveComponentData>(m_data);
      const auto removed = data.removed.json();
      return replication::buildAddComponent(data.objectUUID, data.registryKey, &removed);
    }
    case CommandKind::duplicateObject:
    {
      const auto& data = std::get<DuplicateObjectData>(m_data);
      return replication::buildRemoveSubtree(data.duplicateUUID);
    }
    case CommandKind::instantiatePrefab:
    {
      const auto& data = std::get<InstantiatePrefabData>(m_data);
      return replication::buildRemoveSubtree(data.instanceUUID);
    }
    case CommandKind::pasteObject:
    case CommandKind::cutObject:
      return buildSubtreeJSON(true);
    case CommandKind::addSceneScript:
    case CommandKind::removeSceneScript:
    case CommandKind::reorderSceneScript:
    case CommandKind::setSceneScriptFields:
      return buildSceneScriptUndoJSON();
    default:
      throw std::logic_error("EditCommand::buildUndoJSON: not a sceneEdit-form command");
  }
}

nlohmann::json EditCommand::buildRedoJSON(const ObjectManager& objectManager) const
{
  (void)objectManager; // every sceneEdit-form redo below builds straight from stored fields

  switch (m_kind)
  {
    case CommandKind::addObject:
    {
      // Recreate with the same uuid the command already names - the entry that stays on the undo stack
      // after this redo still targets data.objectUUID, so a fresh, server-minted uuid here would leave
      // the next undo refusing with targetMissing against an object the scene never actually lost.
      const auto& data = std::get<AddObjectData>(m_data);
      return data.parentUUID
        ? replication::buildAddObject(data.name, &*data.parentUUID, &data.objectUUID)
        : replication::buildAddObject(data.name, nullptr, &data.objectUUID);
    }
    case CommandKind::removeObject:
    {
      // The ordinary removeObject op, by uuid - the entry undo() moved onto the redo stack still targets
      // data.objectUUID (undo() preserves it, unlike a fresh-uuid creation), so redoing it is exactly what
      // the original edit did.
      const auto& data = std::get<RemoveObjectData>(m_data);
      return replication::buildRemoveObject(data.objectUUID);
    }
    case CommandKind::reparentObject:
    {
      const auto& data = std::get<ReparentObjectData>(m_data);
      return data.afterParentUUID
        ? replication::buildReparentObject(data.objectUUID, &*data.afterParentUUID)
        : replication::buildReparentObject(data.objectUUID);
    }
    case CommandKind::reorderObject:
    {
      const auto& data = std::get<ReorderObjectData>(m_data);
      return replication::buildReorderObject(data.objectUUID,
                                             data.afterParentUUID ? &*data.afterParentUUID : nullptr,
                                             data.afterIndex);
    }
    case CommandKind::renameObject:
    {
      const auto& data = std::get<RenameObjectData>(m_data);
      return replication::buildRenameObject(data.objectUUID, data.afterName);
    }
    case CommandKind::addComponent:
    {
      const auto& data = std::get<AddComponentData>(m_data);
      if (data.registryKey == "Script")
      {
        return replication::buildAddScript(data.objectUUID, data.className);
      }

      if (!data.added)
      {
        return replication::buildAddComponent(data.objectUUID, data.registryKey);
      }

      const auto added = data.added->json();
      return replication::buildAddComponent(data.objectUUID, data.registryKey, &added);
    }
    case CommandKind::removeComponent:
    {
      const auto& data = std::get<RemoveComponentData>(m_data);
      const auto descriptor = buildDescriptorComponent(objectManager, data.registryKey, data.className);
      return replication::buildRemoveComponent(data.objectUUID, descriptor);
    }
    case CommandKind::duplicateObject:
    {
      const auto& data = std::get<DuplicateObjectData>(m_data);
      return replication::buildDuplicateObject(data.sourceUUID, &data.duplicateUUID);
    }
    case CommandKind::instantiatePrefab:
    {
      const auto& data = std::get<InstantiatePrefabData>(m_data);
      return data.parentUUID
        ? replication::buildInstantiatePrefab(data.prefabUUID, &*data.parentUUID, &data.instanceUUID)
        : replication::buildInstantiatePrefab(data.prefabUUID, nullptr, &data.instanceUUID);
    }
    case CommandKind::pasteObject:
    case CommandKind::cutObject:
      return buildSubtreeJSON(false);
    case CommandKind::addSceneScript:
    case CommandKind::removeSceneScript:
    case CommandKind::reorderSceneScript:
    case CommandKind::setSceneScriptFields:
      return buildSceneScriptRedoJSON();
    default:
      throw std::logic_error("EditCommand::buildRedoJSON: not a sceneEdit-form command");
  }
}

net::Message EditCommand::buildUndoMessage(const ObjectManager& objectManager) const
{
  switch (m_kind)
  {
    case CommandKind::componentEdit:
    {
      const auto& data = std::get<ComponentEditData>(m_data);
      const auto component = buildDescriptorComponent(objectManager, data.registryKey, data.className);
      component->loadFromJSON(data.before.json());
      return replication::buildComponentEdit(data.objectUUID, component);
    }
    case CommandKind::addAsset:
    {
      const auto& data = std::get<AddAssetData>(m_data);
      return replication::packRemoveAsset(replication::buildRemoveAsset(data.assetUUID));
    }
    case CommandKind::replaceAsset:
    {
      const auto& data = std::get<ReplaceAssetData>(m_data);
      return replication::packAddAsset(
        buildAddAssetJSON(data.assetUUID, data.type, data.beforePath, data.beforeClassName,
                          data.beforeBody));
    }
    case CommandKind::renameAsset:
    {
      const auto& data = std::get<RenameAssetData>(m_data);
      return replication::packRenameAsset(
        replication::buildRenameAsset(data.assetUUID, data.beforeDisplayName));
    }
    case CommandKind::setModelSkeleton:
    {
      const auto& data = std::get<SetModelSkeletonData>(m_data);
      return replication::packSetModelSkeleton(
        replication::buildSetModelSkeleton(data.assetUUID, data.beforeSkeleton));
    }
    case CommandKind::removeAsset:
    {
      const auto& data = std::get<RemoveAssetData>(m_data);
      if (data.terrain)
      {
        return replication::packAddAsset(terrainRestoreAssetJson(*data.terrain));
      }

      return replication::packAddAsset(
        buildAddAssetJSON(data.assetUUID, data.type, data.path, data.className, data.body,
                          data.displayName, data.skeleton));
    }
    default:
      throw std::logic_error("EditCommand::buildUndoMessage: not a networkMessage-form command");
  }
}

net::Message EditCommand::buildRedoMessage(const ObjectManager& objectManager) const
{
  switch (m_kind)
  {
    case CommandKind::componentEdit:
    {
      const auto& data = std::get<ComponentEditData>(m_data);
      const auto component = buildDescriptorComponent(objectManager, data.registryKey, data.className);
      component->loadFromJSON(data.after.json());
      return replication::buildComponentEdit(data.objectUUID, component);
    }
    case CommandKind::addAsset:
    {
      const auto& data = std::get<AddAssetData>(m_data);
      if (data.terrain)
      {
        return replication::packAddAsset(terrainRestoreAssetJson(*data.terrain));
      }

      return replication::packAddAsset(
        buildAddAssetJSON(data.assetUUID, data.type, data.path, data.className, data.body, data.displayName,
                          data.skeleton));
    }
    case CommandKind::replaceAsset:
    {
      const auto& data = std::get<ReplaceAssetData>(m_data);
      return replication::packAddAsset(
        buildAddAssetJSON(data.assetUUID, data.type, data.afterPath, data.afterClassName,
                          data.afterBody));
    }
    case CommandKind::renameAsset:
    {
      const auto& data = std::get<RenameAssetData>(m_data);
      return replication::packRenameAsset(
        replication::buildRenameAsset(data.assetUUID, data.afterDisplayName));
    }
    case CommandKind::setModelSkeleton:
    {
      const auto& data = std::get<SetModelSkeletonData>(m_data);
      return replication::packSetModelSkeleton(
        replication::buildSetModelSkeleton(data.assetUUID, data.afterSkeleton));
    }
    case CommandKind::removeAsset:
    {
      const auto& data = std::get<RemoveAssetData>(m_data);
      return replication::packRemoveAsset(replication::buildRemoveAsset(data.assetUUID));
    }
    default:
      throw std::logic_error("EditCommand::buildRedoMessage: not a networkMessage-form command");
  }
}

}
