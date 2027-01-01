#include "EditDependencies.h"
#include "EditCommand.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <string_view>
#include <variant>
#include <vector>

namespace edits {

namespace {
  constexpr std::string_view existenceFacet = "existence";
  constexpr std::string_view referenceFacet = "reference";
  constexpr std::string_view nameFacet = "name";
  constexpr std::string_view placementFacet = "placement";
  constexpr std::string_view sceneScriptsFacet = "sceneScripts";
  constexpr std::string_view terrainFacet = "terrain";
  constexpr std::string_view skeletonFacet = "skeleton";

  EditTarget target(const uuids::uuid& uuid, const std::string_view facet)
  {
    return { uuid, std::string(facet) };
  }

  std::string componentFacet(const std::string& registryKey, const std::string& className)
  {
    if (registryKey == "Script")
    {
      return "component:script:" + className;
    }

    // An object holds one collider, so every collider key names the same slot.
    constexpr std::array<std::string_view, 7> colliderKeys{ "Box", "Sphere", "Capsule", "Cylinder", "ConvexMesh",
                                                            "Terrain", "StaticMesh" };
    const bool collider = std::ranges::find(colliderKeys, registryKey) != colliderKeys.end();

    return "component:" + (collider ? std::string("Collider") : registryKey);
  }

  void addReference(std::vector<EditTarget>& targets, const std::optional<uuids::uuid>& uuid)
  {
    if (uuid)
    {
      targets.push_back(target(*uuid, referenceFacet));
    }
  }

  void addSubtree(std::vector<EditTarget>& targets, const nlohmann::json& node)
  {
    if (const auto uuid = uuids::uuid::from_string(node.value("uuid", std::string{})))
    {
      targets.push_back(target(*uuid, existenceFacet));
    }

    const auto children = node.value("children", nlohmann::json::array());
    for (const auto& child : children)
    {
      addSubtree(targets, child);
    }
  }

  // A component may name an asset or another object anywhere in its JSON.
  void addNamedUUIDs(std::vector<EditTarget>& targets, const nlohmann::json& node, const uuids::uuid& own)
  {
    if (node.is_string())
    {
      const auto uuid = uuids::uuid::from_string(node.get<std::string>());
      if (uuid && !uuid->is_nil() && *uuid != own)
      {
        targets.push_back(target(*uuid, referenceFacet));
      }
    }
    else if (node.is_structured())
    {
      for (const auto& child : node)
      {
        addNamedUUIDs(targets, child, own);
      }
    }
  }

  bool collectUUIDs(std::vector<uuids::uuid>& uuids, const nlohmann::json& node, const std::size_t depth)
  {
    if (depth > maxObjectDepth || !node.is_object())
    {
      return false;
    }

    const auto field = node.find("uuid");
    if (field == node.end() || !field->is_string())
    {
      return false;
    }

    const auto uuid = uuids::uuid::from_string(field->get<std::string>());
    if (!uuid || uuid->is_nil())
    {
      return false;
    }

    uuids.push_back(*uuid);

    const auto children = node.find("children");
    if (children == node.end())
    {
      return true;
    }

    return children->is_array() && std::ranges::all_of(*children, [&](const nlohmann::json& child) {
      return collectUUIDs(uuids, child, depth + 1);
    });
  }

  void addDescendants(std::vector<EditTarget>& targets, const Object& object)
  {
    for (const auto& child : object.getChildren())
    {
      targets.push_back(target(child->getUUID(), existenceFacet));
      addDescendants(targets, *child);
    }
  }

  std::vector<EditTarget> creationTargets(const uuids::uuid& created, const std::optional<uuids::uuid>& parent,
                                          const std::optional<uuids::uuid>& source)
  {
    std::vector<EditTarget> targets{ target(created, existenceFacet) };
    addReference(targets, parent);
    addReference(targets, source);
    return targets;
  }

  std::vector<EditTarget> placementTargets(const uuids::uuid& object, const std::optional<uuids::uuid>& before,
                                           const std::optional<uuids::uuid>& after)
  {
    std::vector<EditTarget> targets{ target(object, placementFacet) };
    addReference(targets, before);
    addReference(targets, after);
    return targets;
  }
}

bool targetsOverlap(const EditTarget& first, const EditTarget& second)
{
  if (first.uuid != second.uuid)
  {
    return false;
  }

  if (first.facet == existenceFacet || second.facet == existenceFacet)
  {
    return true;
  }

  return first.facet == second.facet && first.facet != referenceFacet;
}

struct EditCommand::TargetCollector {
  using Targets = std::vector<EditTarget>;

  Targets operator()(const ComponentEditData& data) const
  {
    Targets targets{ target(data.objectUUID, componentFacet(data.registryKey, data.className)) };
    addNamedUUIDs(targets, data.before.fields(), data.objectUUID);
    addNamedUUIDs(targets, data.after.fields(), data.objectUUID);
    return targets;
  }

  Targets operator()(const AddComponentData& data) const
  {
    Targets targets{ target(data.objectUUID, componentFacet(data.registryKey, data.className)) };
    if (data.added)
    {
      addNamedUUIDs(targets, data.added->fields(), data.objectUUID);
    }

    return targets;
  }

  Targets operator()(const RemoveComponentData& data) const
  {
    Targets targets{ target(data.objectUUID, componentFacet(data.registryKey, data.className)) };
    addNamedUUIDs(targets, data.removed.fields(), data.objectUUID);
    return targets;
  }

  Targets operator()(const RenameObjectData& data) const
  {
    return { target(data.objectUUID, nameFacet) };
  }

  Targets operator()(const ReparentObjectData& data) const
  {
    return placementTargets(data.objectUUID, data.beforeParentUUID, data.afterParentUUID);
  }

  Targets operator()(const ReorderObjectData& data) const
  {
    return placementTargets(data.objectUUID, data.beforeParentUUID, data.afterParentUUID);
  }

  Targets operator()(const AddObjectData& data) const
  {
    return creationTargets(data.objectUUID, data.parentUUID, std::nullopt);
  }

  Targets operator()(const RemoveObjectData& data) const
  {
    auto targets = creationTargets(data.objectUUID, data.parentUUID, std::nullopt);
    addSubtree(targets, nlohmann::json::parse(data.removedSubtreeJSON));
    return targets;
  }

  Targets operator()(const DuplicateObjectData& data) const
  {
    return creationTargets(data.duplicateUUID, data.parentUUID, data.sourceUUID);
  }

  Targets operator()(const InstantiatePrefabData& data) const
  {
    return creationTargets(data.instanceUUID, data.parentUUID, data.prefabUUID);
  }

  Targets operator()(const SubtreeData& data) const
  {
    auto targets = creationTargets(data.objectUUID, data.parentUUID, std::nullopt);
    addSubtree(targets, nlohmann::json::parse(data.subtreeJSON));
    return targets;
  }

  Targets operator()(const AddAssetData& data) const
  {
    return { target(data.assetUUID, existenceFacet) };
  }

  Targets operator()(const ReplaceAssetData& data) const
  {
    return { target(data.assetUUID, existenceFacet) };
  }

  Targets operator()(const RemoveAssetData& data) const
  {
    return { target(data.assetUUID, existenceFacet) };
  }

  Targets operator()(const RenameAssetData& data) const
  {
    return { target(data.assetUUID, nameFacet) };
  }

  Targets operator()(const SetModelSkeletonData& data) const
  {
    Targets targets{ target(data.assetUUID, skeletonFacet) };
    for (const auto& skeleton : { data.beforeSkeleton, data.afterSkeleton })
    {
      if (!skeleton.is_nil())
      {
        targets.push_back(target(skeleton, referenceFacet));
      }
    }

    return targets;
  }

  Targets operator()(const AddSceneScriptData& data) const
  {
    return { target(data.sceneUUID, sceneScriptsFacet) };
  }

  Targets operator()(const RemoveSceneScriptData& data) const
  {
    return { target(data.sceneUUID, sceneScriptsFacet) };
  }

  Targets operator()(const ReorderSceneScriptData& data) const
  {
    return { target(data.sceneUUID, sceneScriptsFacet) };
  }

  Targets operator()(const SetSceneScriptFieldsData& data) const
  {
    return { target(data.sceneUUID, sceneScriptsFacet) };
  }

  Targets operator()(const TerrainStrokeData& data) const
  {
    return { target(data.terrainUUID, terrainFacet) };
  }
};

std::optional<std::vector<uuids::uuid>> subtreeUUIDs(const nlohmann::json& root)
{
  std::vector<uuids::uuid> uuids;
  if (!collectUUIDs(uuids, root, 0))
  {
    return std::nullopt;
  }

  return uuids;
}

std::vector<EditTarget> EditCommand::targets() const
{
  return std::visit(TargetCollector{}, m_data);
}

void addLiveDescendants(std::vector<EditTarget>& targets, const std::vector<EditCommand>& entry,
                        const ObjectManager& objectManager)
{
  for (const auto& command : entry)
  {
    const auto kind = command.kind();
    if (kind != CommandKind::addObject && kind != CommandKind::duplicateObject
        && kind != CommandKind::instantiatePrefab && kind != CommandKind::pasteObject)
    {
      continue;
    }

    if (const auto created = objectManager.getObjectByUUID(command.primaryUUID()))
    {
      addDescendants(targets, *created);
    }
  }
}

}
