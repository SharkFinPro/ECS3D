#include "ProjectPacker.h"
#include "assets/AssetRegistry.h"
#include "scenes/SceneManager.h"
#include "scenes/SceneAsset.h"
#include "terrain/TerrainStore.h"
#include "WireTypes.h"
#include <Protocol.h>
#include <stdexcept>
#include <utility>
#include <vector>

ProjectPacker::ProjectPacker(AssetRegistry* assetRegistry,
                             SceneManager* sceneManager,
                             std::shared_ptr<ComponentRegistry> componentRegistry,
                             terrain::TerrainStore* terrainStore)
  : m_assetRegistry(assetRegistry),
    m_sceneManager(sceneManager),
    m_componentRegistry(std::move(componentRegistry)),
    m_terrainStore(terrainStore)
{}

void ProjectPacker::pack(net::Message& message) const
{
  // Same shape as ProjectSerializer::serialize: the flat file assets, then every scene's object tree,
  // then the current scene uuid.
  m_assetRegistry->pack(message);

  const auto& scenes = m_sceneManager->getScenes();
  message.write(static_cast<uint32_t>(scenes.size()));
  for (const auto& [uuid, scene] : scenes)
  {
    scene->pack(message);
  }

  const auto currentScene = m_sceneManager->getCurrentScene();
  message.writeString(currentScene ? uuids::to_string(currentScene->getUUID()) : "");
  message.write(m_projectLoadId);
  message.write(m_projectFingerprint);

  const auto terrainUUIDs = m_terrainStore ? m_terrainStore->terrains() : std::vector<uuids::uuid>{};
  message.write(static_cast<uint32_t>(terrainUUIDs.size()));
  for (const auto& uuid : terrainUUIDs)
  {
    const auto* description = m_terrainStore->description(uuid);
    const auto volume = m_terrainStore->find(uuid);

    message.write(uuid);
    message.write(description->voxelSize);
    message.write(m_terrainStore->expectedChunks(uuid).value_or(static_cast<uint32_t>(volume->chunks().size())));
    message.write(static_cast<uint32_t>(description->palette.size()));
    for (const auto& material : description->palette)
    {
      message.writeString(material.name);
      message.write(material.albedoTexture);
      message.write(material.specularTexture);
      message.write(material.color.r);
      message.write(material.color.g);
      message.write(material.color.b);
      message.write(material.physicsMaterial);
    }
  }
}

void ProjectPacker::setProjectLoadId(const uuids::uuid& id)
{
  m_projectLoadId = id;
}

const uuids::uuid& ProjectPacker::getProjectLoadId() const
{
  return m_projectLoadId;
}

void ProjectPacker::setProjectFingerprint(const uint64_t fingerprint)
{
  m_projectFingerprint = fingerprint;
}

uint64_t ProjectPacker::getProjectFingerprint() const
{
  return m_projectFingerprint;
}

void ProjectPacker::unpack(const net::Message& message)
{
  net::MessageReader reader(message);
  unpack(reader);
}

void ProjectPacker::unpack(net::MessageReader& reader)
{
  // Atomic load (mirrors ProjectSerializer::deserialize): parse everything that can throw into local
  // instances first, while the live AssetRegistry/SceneManager are untouched.
  AssetRegistry parsedAssets;
  parsedAssets.unpack(reader);

  const uint32_t sceneCount = reader.read<uint32_t>();
  std::vector<std::shared_ptr<SceneAsset>> parsedScenes;
  parsedScenes.reserve(sceneCount);
  for (uint32_t i = 0; i < sceneCount; ++i)
  {
    parsedScenes.push_back(SceneAsset::unpack(reader, m_componentRegistry));
  }

  const std::string currentSceneUUID = reader.readString();
  const auto parsedLoadId = reader.read<uuids::uuid>();
  const auto parsedFingerprint = reader.read<uint64_t>();

  const uint32_t terrainCount = reader.read<uint32_t>();
  if (terrainCount > maxSnapshotTerrains)
  {
    throw std::runtime_error("Snapshot names too many terrains");
  }

  std::vector<terrain::TerrainDescription> parsedTerrains;
  parsedTerrains.reserve(terrainCount);
  for (uint32_t i = 0; i < terrainCount; ++i)
  {
    terrain::TerrainDescription description;
    description.uuid = reader.read<uuids::uuid>();
    description.voxelSize = reader.read<float>();
    description.chunkCount = reader.read<uint32_t>();

    const uint32_t paletteSize = reader.read<uint32_t>();
    if (paletteSize > terrain::maxPaletteSize)
    {
      throw std::runtime_error("Snapshot terrain palette is too large");
    }

    description.palette.reserve(paletteSize);
    for (uint32_t k = 0; k < paletteSize; ++k)
    {
      terrain::TerrainMaterial material;
      material.name = reader.readString();
      material.albedoTexture = reader.read<uuids::uuid>();
      material.specularTexture = reader.read<uuids::uuid>();
      material.color.r = reader.read<float>();
      material.color.g = reader.read<float>();
      material.color.b = reader.read<float>();
      material.physicsMaterial = reader.read<uuids::uuid>();
      description.palette.push_back(std::move(material));
    }

    if (!terrain::isValidDescription(description))
    {
      throw std::runtime_error("Snapshot terrain description is invalid");
    }

    parsedTerrains.push_back(std::move(description));
  }

  // Commit phase: nothing below throws, so the swap to the new project is all-or-nothing. A fresh
  // snapshot must REPLACE the current state (the registries are keyed and won't overwrite), so clear
  // first.
  m_projectLoadId = parsedLoadId;
  m_projectFingerprint = parsedFingerprint;
  m_sceneManager->clear();
  *m_assetRegistry = std::move(parsedAssets);

  for (const auto& scene : parsedScenes)
  {
    // Two scenes cannot share a display name - it is the AssetRegistry key a scene is looked up and
    // selected by - so resolve a collision here, before that key is derived, rather than letting the
    // second scene silently drop from the registry.
    if (auto uniqueName = m_sceneManager->uniqueSceneName(scene->getUUID(), scene->getName(),
          [&](const std::string& candidate) {
            return m_assetRegistry->isPathOwnedByOther(candidate, scene->getUUID());
          });
        uniqueName != scene->getName())
    {
      scene->setName(std::move(uniqueName));
    }

    m_sceneManager->addScene(scene);

    // Register the scene as an asset too (matches deserialize), so it shows up in the editor's asset
    // browser. AssetRegistry::pack ignores Scene records, so this doesn't double-pack.
    m_assetRegistry->registerAsset({ .uuid = scene->getUUID(), .type = AssetType::Scene, .path = scene->getName() });
  }

  if (!currentSceneUUID.empty())
  {
    if (const auto parsed = uuids::uuid::from_string(currentSceneUUID); parsed.has_value())
    {
      if (const auto scene = m_sceneManager->getScene(parsed.value()))
      {
        m_sceneManager->loadScene(scene);
      }
    }
  }

  if (m_terrainStore)
  {
    m_terrainStore->reconcile(*m_assetRegistry);
    for (const auto& description : parsedTerrains)
    {
      m_terrainStore->applyDescription(description);
    }
  }
}
