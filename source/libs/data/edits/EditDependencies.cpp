#include "EditDependencies.h"
#include "EditCommand.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <variant>
#include <vector>

namespace edits {

namespace {
  constexpr std::string_view existenceFacet = "existence";
  constexpr std::string_view referenceFacet = "reference";
  constexpr std::string_view nameFacet = "name";
  constexpr std::string_view placementFacet = "placement";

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
    constexpr std::array<std::string_view, 6> colliderKeys{ "Box", "Sphere", "Capsule", "Cylinder", "ConvexMesh",
                                                            "Terrain" };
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

std::vector<EditTarget> EditCommand::targets() const
{
  switch (m_kind)
  {
    case CommandKind::componentEdit:
    {
      const auto& data = std::get<ComponentEditData>(m_data);
      return { target(data.objectUUID, componentFacet(data.registryKey, data.className)) };
    }
    case CommandKind::addComponent:
    {
      const auto& data = std::get<AddComponentData>(m_data);
      return { target(data.objectUUID, componentFacet(data.registryKey, data.className)) };
    }
    case CommandKind::removeComponent:
    {
      const auto& data = std::get<RemoveComponentData>(m_data);
      return { target(data.objectUUID, componentFacet(data.registryKey, data.className)) };
    }
    case CommandKind::renameObject:
      return { target(primaryUUID(), nameFacet) };
    case CommandKind::reparentObject:
    {
      const auto& data = std::get<ReparentObjectData>(m_data);
      return placementTargets(data.objectUUID, data.beforeParentUUID, data.afterParentUUID);
    }
    case CommandKind::reorderObject:
    {
      const auto& data = std::get<ReorderObjectData>(m_data);
      return placementTargets(data.objectUUID, data.beforeParentUUID, data.afterParentUUID);
    }
    case CommandKind::addObject:
    {
      const auto& data = std::get<AddObjectData>(m_data);
      return creationTargets(data.objectUUID, data.parentUUID, std::nullopt);
    }
    case CommandKind::removeObject:
    {
      const auto& data = std::get<RemoveObjectData>(m_data);
      auto targets = creationTargets(data.objectUUID, data.parentUUID, std::nullopt);
      addSubtree(targets, nlohmann::json::parse(data.removedSubtreeJSON));
      return targets;
    }
    case CommandKind::duplicateObject:
    {
      const auto& data = std::get<DuplicateObjectData>(m_data);
      return creationTargets(data.duplicateUUID, data.parentUUID, data.sourceUUID);
    }
    case CommandKind::instantiatePrefab:
    {
      const auto& data = std::get<InstantiatePrefabData>(m_data);
      return creationTargets(data.instanceUUID, data.parentUUID, data.prefabUUID);
    }
    case CommandKind::addAsset:
    case CommandKind::replaceAsset:
    case CommandKind::removeAsset:
      return { target(primaryUUID(), existenceFacet) };
    case CommandKind::renameAsset:
      return { target(primaryUUID(), nameFacet) };
    case CommandKind::addSceneScript:
    case CommandKind::removeSceneScript:
    case CommandKind::reorderSceneScript:
    case CommandKind::setSceneScriptFields:
      return { target(primaryUUID(), "sceneScripts") };
    case CommandKind::terrainStroke:
      return { target(primaryUUID(), "terrain") };
  }

  throw std::logic_error("EditCommand::targets: unhandled kind");
}

}
