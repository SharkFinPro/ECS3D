#include "AssetRegistry.h"
#include "AssetRecordValidation.h"
#include "particles/ParticleEffect.h"
#include <nlohmann/json.hpp>
#include <Log.h>
#include <Protocol.h>
#include <RefusalLog.h>
#include <algorithm>
#include <atomic>
#include <utility>
#include <vector>

namespace {
  // A prefab body is stored dumped (like Script::m_fields on the wire); parse leniently - never throw on a
  // hand-edited or wire-corrupted blob - and require it to be a usable object. An empty or malformed body
  // is refused rather than registered, matching the guarantee getPrefabBody/loadFromJSON already rely on:
  // any registered prefab has a body ObjectManager::instantiate can actually use.
  bool isUsablePrefabBody(const std::string& body)
  {
    const auto parsed = nlohmann::json::parse(body, nullptr, false);

    return !parsed.is_discarded() && parsed.is_object();
  }

  size_t nextVersion()
  {
    static std::atomic<size_t> last{ 0 };

    return ++last;
  }

  bool isCanonicalTerrainRecord(const AssetRecord& record)
  {
    return !record.uuid.is_nil() && record.path == terrainAssetPath(record.uuid) && record.className.empty()
           && record.body.empty();
  }

  const char* animationKind(const AssetType type)
  {
    switch (type)
    {
      case AssetType::Skeleton: return "skeleton";
      case AssetType::Ragdoll: return "ragdoll";
      case AssetType::BlendSpace: return "blend space";
      default: return "animation clip";
    }
  }

  const char* bodyListName(const AssetType type)
  {
    switch (type)
    {
      case AssetType::ParticleEffect: return "particleEffects";
      case AssetType::PhysicsMaterial: return "physicsMaterials";
      case AssetType::Skeleton: return "skeletons";
      case AssetType::Ragdoll: return "ragdolls";
      case AssetType::BlendSpace: return "blendSpaces";
      default: return "animationClips";
    }
  }
}

std::string terrainAssetPath(const uuids::uuid& uuid)
{
  return "terrain/" + uuids::to_string(uuid);
}

uuids::uuid skeletonOf(const nlohmann::json& asset)
{
  const auto field = asset.find("skeleton");
  if (field == asset.end() || !field->is_string())
  {
    return {};
  }

  return uuids::uuid::from_string(field->get<std::string>()).value_or(uuids::uuid{});
}

void AssetRegistry::registerAsset(const AssetRecord& record, RefusalLog* refusals)
{
  if (record.type == AssetType::Prefab && !isUsablePrefabBody(record.body))
  {
    return;
  }

  if (record.type == AssetType::ParticleEffect && !isLoadableEffectBody(record.body))
  {
    refuseOrWarn(refusals, LogCategory::assets,
                 "Refused particle effect '" + printableText(record.path) + "': its body does not load.");

    return;
  }

  if (record.type == AssetType::PhysicsMaterial && !isLoadablePhysicsMaterialBody(record.body))
  {
    refuseOrWarn(refusals, LogCategory::assets,
                 "Refused physics material '" + printableText(record.path) + "': its body does not load.");

    return;
  }

  if (record.type == AssetType::Terrain && !isCanonicalTerrainRecord(record))
  {
    refuseOrWarn(refusals, LogCategory::assets,
                 "Refused terrain record '" + printableText(record.path) + "': not the canonical record.");

    return;
  }

  ParsedAnimationAsset parsed;
  if (const auto problem = isAnimationAsset(record.type) ? animationRecordProblem(*this, record, &parsed)
                                                         : std::nullopt)
  {
    const std::string kind = animationKind(record.type);
    refuseOrWarn(refusals, LogCategory::assets,
                 "Refused " + kind + " '" + printableText(record.path) + "': " + printableText(*problem) + ".");

    return;
  }

  if (const auto pathIt = m_loadedPaths.find(record.path);
      !record.path.empty() && pathIt != m_loadedPaths.end())
  {
    // Types that carry a body are the assets whose payload can change after registration: re-saving
    // under an existing name updates the body in place and KEEPS the original uuid, so a script or scene
    // holding that uuid keeps working. Every other type is first-wins (re-importing a file is a no-op).
    // The body was already validated above, so a corrupt update never overwrites a good one.
    if (const auto existing = m_assets.find(pathIt->second);
        carriesBody(record.type) && existing != m_assets.end() && existing->second.type == record.type)
    {
      existing->second.body = record.body;
      keepParsed(existing->first, std::move(parsed));
      m_version = nextVersion();
    }

    return;
  }

  // One Script record per class: a file-backed registration that arrives after a compiled-class record
  // (or the reverse) fills in the missing path instead of adding a second record.
  if (record.type == AssetType::Script && !record.className.empty())
  {
    for (auto& [uuid, existing] : m_assets)
    {
      if (existing.type != AssetType::Script || existing.className != record.className)
      {
        continue;
      }

      if (existing.path.empty() && !record.path.empty())
      {
        existing.path = record.path;
        m_loadedPaths.emplace(record.path, uuid);
        m_version = nextVersion();
      }
      else
      {
        Log::debug(LogCategory::assets, "Dropped script record '" + printableText(record.path) + "': class '"
          + printableText(record.className) + "' is already registered from '" + printableText(existing.path) + "'.");
      }

      return;
    }
  }

  // A uuid owns one record: a repeat under a new path is dropped whole, or its path key would outlive the
  // record and block that path for any other asset after removeAsset.
  if (const auto existing = m_assets.find(record.uuid); existing != m_assets.end())
  {
    Log::debug(LogCategory::assets, "Dropped record '" + printableText(record.path)
      + "': uuid is already registered from '" + printableText(existing->second.path) + "'.");

    return;
  }

  m_assets.emplace(record.uuid, record);
  keepParsed(record.uuid, std::move(parsed));

  if (!record.path.empty())
  {
    m_loadedPaths.emplace(record.path, record.uuid);
  }

  m_version = nextVersion();
}

void AssetRegistry::keepParsed(const uuids::uuid& uuid, ParsedAnimationAsset parsed)
{
  if (parsed.skeleton || parsed.clip || parsed.ragdoll || parsed.blendSpace)
  {
    m_animations.insert_or_assign(uuid, std::move(parsed));
  }
}

void AssetRegistry::renameAsset(const uuids::uuid& uuid, const std::string& displayName)
{
  const auto it = m_assets.find(uuid);
  if (it == m_assets.end())
  {
    return;
  }

  // Display-only: `path` (the key, and the name-key for prefabs/scenes) stays put, so nothing that
  // resolves the asset by path or uuid is disturbed - only the shown name changes.
  it->second.displayName = displayName;
  m_version = nextVersion();
}

bool AssetRegistry::setModelSkeleton(const uuids::uuid& model, const uuids::uuid& skeleton)
{
  const auto it = m_assets.find(model);
  if (it == m_assets.end() || it->second.type != AssetType::Model || it->second.skeleton == skeleton)
  {
    return false;
  }

  it->second.skeleton = skeleton;
  m_version = nextVersion();

  return true;
}

bool AssetRegistry::setScriptKind(const uuids::uuid& uuid, const ScriptKind kind, const bool hasPreview)
{
  const auto it = m_assets.find(uuid);
  if (it == m_assets.end() || it->second.type != AssetType::Script
      || (it->second.scriptKind == kind && it->second.hasPreview == hasPreview))
  {
    return false;
  }

  it->second.scriptKind = kind;
  it->second.hasPreview = hasPreview;
  m_version = nextVersion();

  return true;
}

void AssetRegistry::removeAsset(const uuids::uuid& uuid)
{
  const auto it = m_assets.find(uuid);
  if (it == m_assets.end())
  {
    return;
  }

  // Free the path key too so its name (a prefab/scene display name, or a file path) can be registered
  // again later. Guard on the mapping actually pointing back at this uuid - a first-wins collision earlier
  // may have left the key owned by a different record.
  if (const auto pathIt = m_loadedPaths.find(it->second.path);
      pathIt != m_loadedPaths.end() && pathIt->second == uuid)
  {
    m_loadedPaths.erase(pathIt);
  }

  m_effectCache.erase(uuid);
  m_animations.erase(uuid);
  m_assets.erase(it);
  m_version = nextVersion();
}

void AssetRegistry::clear()
{
  m_assets.clear();
  m_loadedPaths.clear();
  m_effectCache.clear();
  m_animations.clear();
  m_version = nextVersion();
}

size_t AssetRegistry::getVersion() const
{
  return m_version;
}

const AssetRecord* AssetRegistry::getByUUID(const uuids::uuid& uuid) const
{
  const auto it = m_assets.find(uuid);

  return it != m_assets.end() ? &it->second : nullptr;
}

const AssetRecord* AssetRegistry::getByUUIDOfType(const uuids::uuid& uuid, const AssetType type) const
{
  const auto* record = getByUUID(uuid);
  if (!record || record->type != type)
  {
    return nullptr;
  }

  return record;
}

const AssetRecord* AssetRegistry::getByPath(const std::string& path) const
{
  const auto pathIt = m_loadedPaths.find(path);
  if (pathIt == m_loadedPaths.end())
  {
    return nullptr;
  }

  return getByUUID(pathIt->second);
}

bool AssetRegistry::isPathOwnedByOther(const std::string& path, const uuids::uuid& self) const
{
  const auto* owner = getByPath(path);
  return owner && owner->uuid != self;
}

const std::unordered_map<uuids::uuid, AssetRecord>& AssetRegistry::getAssets() const
{
  return m_assets;
}

nlohmann::json AssetRegistry::getPrefabBody(const uuids::uuid& uuid) const
{
  const auto* record = getByUUID(uuid);
  if (!record || record->type != AssetType::Prefab || record->body.empty())
  {
    return nullptr;
  }

  // The body is stored dumped (like Script::m_fields on the wire); parse leniently so a corrupt blob
  // yields a null json the caller skips, rather than throwing inside the server's tick loop.
  auto body = nlohmann::json::parse(record->body, nullptr, false);

  return body.is_discarded() || !body.is_object() ? nlohmann::json(nullptr) : body;
}

std::shared_ptr<const ParticleEffect> AssetRegistry::particleEffect(const uuids::uuid& uuid) const
{
  const auto* record = getByUUIDOfType(uuid, AssetType::ParticleEffect);
  if (!record)
  {
    return nullptr;
  }

  if (const auto cached = m_effectCache.find(uuid);
      cached != m_effectCache.end() && cached->second.body == record->body)
  {
    return cached->second.effect;
  }

  std::shared_ptr<const ParticleEffect> effect;
  if (const auto body = nlohmann::json::parse(record->body, nullptr, false); !body.is_discarded())
  {
    if (auto loaded = ParticleEffect::loadFromJSON(body, nullptr))
    {
      effect = std::make_shared<const ParticleEffect>(std::move(*loaded));
    }
  }

  m_effectCache.insert_or_assign(uuid, ParsedEffect{ record->body, effect });

  return effect;
}

std::shared_ptr<const SkeletonAsset> AssetRegistry::skeleton(const uuids::uuid& uuid) const
{
  const auto it = m_animations.find(uuid);

  return it != m_animations.end() ? it->second.skeleton : nullptr;
}

std::shared_ptr<const AnimationClipAsset> AssetRegistry::animationClip(const uuids::uuid& uuid) const
{
  const auto it = m_animations.find(uuid);

  return it != m_animations.end() ? it->second.clip : nullptr;
}

std::shared_ptr<const RagdollAsset> AssetRegistry::ragdoll(const uuids::uuid& uuid) const
{
  const auto it = m_animations.find(uuid);

  return it != m_animations.end() ? it->second.ragdoll : nullptr;
}

std::shared_ptr<const BlendSpace> AssetRegistry::blendSpace(const uuids::uuid& uuid) const
{
  const auto it = m_animations.find(uuid);

  return it != m_animations.end() ? it->second.blendSpace : nullptr;
}

nlohmann::json AssetRegistry::serialize() const
{
  // Scenes are NOT serialized here - they carry their object tree and belong to the SceneManager.
  // ProjectSerializer merges this with the scene data.
  nlohmann::json data = {
    { "models", nlohmann::json::array() },
    { "textures", nlohmann::json::array() },
    { "scripts", nlohmann::json::array() },
    { "prefabs", nlohmann::json::array() },
    { "particleEffects", nlohmann::json::array() },
    { "physicsMaterials", nlohmann::json::array() },
    { "skeletons", nlohmann::json::array() },
    { "animationClips", nlohmann::json::array() },
    { "ragdolls", nlohmann::json::array() },
    { "blendSpaces", nlohmann::json::array() },
    { "terrains", nlohmann::json::array() },
    { "audio", nlohmann::json::array() }
  };

  // A rename sets a display-name override on the record; write it (append only, omitted when empty) so a
  // renamed asset survives a save/load. The file on disk and `path` never change - only this override.
  const auto withDisplayName = [](nlohmann::json entry, const AssetRecord& record) {
    if (!record.displayName.empty())
    {
      entry["displayName"] = record.displayName;
    }
    return entry;
  };

  for (const auto& [uuid, record] : m_assets)
  {
    const auto uuidString = uuids::to_string(uuid);

    switch (record.type)
    {
      case AssetType::Model:
      {
        auto entry = withDisplayName({ { "name", record.path }, { "filePath", record.path }, { "uuid", uuidString } },
                                     record);
        if (!record.skeleton.is_nil())
        {
          entry["skeleton"] = uuids::to_string(record.skeleton);
        }

        data["models"].push_back(std::move(entry));
        break;
      }
      case AssetType::Texture:
        data["textures"].push_back(withDisplayName({ { "name", record.path }, { "filePath", record.path }, { "uuid", uuidString } }, record));
        break;
      case AssetType::Script:
        // A pathless record is derived from the compile and rebuilt on the next snapshot.
        if (record.path.empty())
        {
          break;
        }

        data["scripts"].push_back(withDisplayName({ { "className", record.className }, { "filePath", record.path }, { "uuid", uuidString } }, record));
        break;
      case AssetType::Prefab:
      {
        // The body travels with the record. Embed it as real JSON (not the dumped string) so the project
        // file stays readable/editable; loadFromJSON dumps it back. A discarded parse would throw on
        // dump(), so a corrupt body is written as null and dropped on the next load.
        auto body = nlohmann::json::parse(record.body, nullptr, false);

        data["prefabs"].push_back(withDisplayName({
          { "name", record.path },
          { "uuid", uuidString },
          { "body", body.is_discarded() ? nlohmann::json(nullptr) : std::move(body) }
        }, record));
        break;
      }
      case AssetType::ParticleEffect:
      case AssetType::PhysicsMaterial:
      case AssetType::Skeleton:
      case AssetType::AnimationClip:
      case AssetType::Ragdoll:
      case AssetType::BlendSpace:
      {
        auto body = nlohmann::json::parse(record.body, nullptr, false);

        data[bodyListName(record.type)].push_back(withDisplayName({
          { "name", record.path },
          { "uuid", uuidString },
          { "body", body.is_discarded() ? nlohmann::json(nullptr) : std::move(body) }
        }, record));
        break;
      }
      case AssetType::Terrain:
        data["terrains"].push_back(withDisplayName({ { "filePath", record.path }, { "uuid", uuidString } }, record));
        break;
      case AssetType::Audio:
        data["audio"].push_back(withDisplayName(
          { { "name", record.path }, { "filePath", record.path }, { "uuid", uuidString } }, record));
        break;
      default:
        break;
    }
  }

  return data;
}

void AssetRegistry::loadFromJSON(const nlohmann::json& assetsData)
{
  if (assetsData.contains("models"))
  {
    for (const auto& assetData : assetsData.at("models"))
    {
      registerAsset({
        .uuid = uuids::uuid::from_string(std::string(assetData.at("uuid"))).value(),
        .type = AssetType::Model,
        .path = assetData.at("filePath"),
        .displayName = assetData.value("displayName", std::string{}),
        .skeleton = skeletonOf(assetData)
      });
    }
  }

  if (assetsData.contains("textures"))
  {
    for (const auto& assetData : assetsData.at("textures"))
    {
      registerAsset({
        .uuid = uuids::uuid::from_string(std::string(assetData.at("uuid"))).value(),
        .type = AssetType::Texture,
        .path = assetData.at("filePath"),
        .displayName = assetData.value("displayName", std::string{})
      });
    }
  }

  if (assetsData.contains("audio"))
  {
    for (const auto& assetData : assetsData.at("audio"))
    {
      registerAsset({
        .uuid = uuids::uuid::from_string(std::string(assetData.at("uuid"))).value(),
        .type = AssetType::Audio,
        .path = assetData.at("filePath"),
        .displayName = assetData.value("displayName", std::string{})
      });
    }
  }

  if (assetsData.contains("terrains"))
  {
    for (const auto& assetData : assetsData.at("terrains"))
    {
      registerAsset({
        .uuid = uuids::uuid::from_string(std::string(assetData.at("uuid"))).value(),
        .type = AssetType::Terrain,
        .path = assetData.at("filePath"),
        .displayName = assetData.value("displayName", std::string{})
      });
    }
  }

  if (assetsData.contains("scripts"))
  {
    for (const auto& assetData : assetsData.at("scripts"))
    {
      registerAsset({
        .uuid = uuids::uuid::from_string(std::string(assetData.at("uuid"))).value(),
        .type = AssetType::Script,
        .path = assetData.at("filePath"),
        .className = assetData.at("className"),
        .displayName = assetData.value("displayName", std::string{})
      });
    }
  }

  if (assetsData.contains("prefabs"))
  {
    for (const auto& assetData : assetsData.at("prefabs"))
    {
      // A prefab without a usable body is nothing - registerAsset refuses it (the same check every other
      // entry point funnels through), so a missing/non-object body just never becomes a record.
      registerAsset({
        .uuid = uuids::uuid::from_string(std::string(assetData.at("uuid"))).value(),
        .type = AssetType::Prefab,
        .path = assetData.at("name"),                 // prefabs key off their display name
        .body = assetData.value("body", nlohmann::json()).dump(),
        .displayName = assetData.value("displayName", std::string{})
      });
    }
  }

  // Skeletons before clips and ragdolls, which need theirs.
  for (const auto type : { AssetType::ParticleEffect, AssetType::PhysicsMaterial, AssetType::Skeleton,
                           AssetType::AnimationClip, AssetType::Ragdoll, AssetType::BlendSpace })
  {
    const char* list = bodyListName(type);
    if (!assetsData.contains(list))
    {
      continue;
    }

    for (const auto& assetData : assetsData.at(list))
    {
      registerAsset({
        .uuid = uuids::uuid::from_string(std::string(assetData.at("uuid"))).value(),
        .type = type,
        .path = assetData.at("name"),
        .body = assetData.value("body", nlohmann::json()).dump(),
        .displayName = assetData.value("displayName", std::string{})
      });
    }
  }
}

void AssetRegistry::pack(net::Message& message) const
{
  // Collect first so we can write a count up front (m_assets also holds Scene records, which - like
  // serialize() - are skipped here; they're carried by the SceneManager). A Prefab carries its whole body
  // inline; every other record writes an empty body string, keeping the entry layout uniform.
  std::vector<const AssetRecord*> records;
  for (const auto& [uuid, record] : m_assets)
  {
    if (record.type == AssetType::Model || record.type == AssetType::Texture
        || record.type == AssetType::Script || record.type == AssetType::Prefab
        || record.type == AssetType::ParticleEffect || record.type == AssetType::Terrain
        || record.type == AssetType::Audio || record.type == AssetType::PhysicsMaterial
        || isAnimationAsset(record.type))
    {
      records.push_back(&record);
    }
  }

  std::partition(records.begin(), records.end(), [](const AssetRecord* record) {
    return record->type != AssetType::AnimationClip && record->type != AssetType::Ragdoll;
  });

  message.write(static_cast<uint32_t>(records.size()));
  for (const auto* record : records)
  {
    message.write(record->type);
    message.writeString(uuids::to_string(record->uuid));
    message.writeString(record->path);
    message.writeString(record->className);   // empty for non-scripts
    message.writeString(record->body);        // empty for non-prefabs and non-effects
    message.writeString(record->displayName); // empty unless renamed (append-only wire field)
    message.write(record->scriptKind);        // Either unless a compiled script (append-only wire field)
    message.write(record->hasPreview);        // false unless a compiled script with a preview (append-only)
    message.writeString(record->skeleton.is_nil() ? std::string{} : uuids::to_string(record->skeleton)); // append-only
  }
}

void AssetRegistry::unpack(net::MessageReader& messageReader)
{
  const uint32_t count = messageReader.read<uint32_t>();
  for (uint32_t i = 0; i < count; ++i)
  {
    const auto type = messageReader.read<AssetType>();
    const auto uuid = uuids::uuid::from_string(messageReader.readString()).value();
    const auto path = messageReader.readString();
    const auto className = messageReader.readString();
    const auto body = messageReader.readString();
    const auto displayName = messageReader.readString();
    const auto scriptKind = messageReader.read<ScriptKind>();
    const auto hasPreview = messageReader.read<bool>();
    const auto skeleton = uuids::uuid::from_string(messageReader.readString()).value_or(uuids::uuid{});

    registerAsset({ .uuid = uuid, .type = type, .path = path, .className = className, .body = body,
                    .displayName = displayName, .scriptKind = scriptKind, .hasPreview = hasPreview,
                    .skeleton = skeleton });
  }
}
