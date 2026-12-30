#ifndef ASSETREGISTRY_H
#define ASSETREGISTRY_H

#include <nlohmann/json_fwd.hpp>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <uuid.h>

class RefusalLog;

struct ParticleEffect;

namespace net {
  class Message;
  class MessageReader;
}

// Packed raw over the wire (AssetRegistry::pack), so only ever APPEND to this enum.
enum class AssetType {
  Unknown,
  Model,
  Texture,
  Scene,
  Script,
  Prefab,
  Terrain,
  ParticleEffect,
  Audio
};

// Which host a Script record's class can attach to. Packed raw over the wire, so only ever APPEND.
enum class ScriptKind : uint8_t {
  Either,
  Object,
  Scene
};

// The one path a Terrain record may carry. A later change names a folder under the project root after it, so
// it must never come from untrusted input: registerAsset refuses any other path.
[[nodiscard]] std::string terrainAssetPath(const uuids::uuid& uuid);

struct AssetRecord {
  uuids::uuid uuid;
  AssetType type = AssetType::Unknown;
  std::string path;        // scenes, prefabs and particle effects store their display name here instead;
                           // terrains terrainAssetPath
  std::string className;   // scripts only
  std::string body;        // prefabs and particle effects only: a serialized Object blob
                           // (Object::serialize().dump()) or the effect JSON
  std::string displayName; // optional rename override: when non-empty it replaces the derived display
                           // name (see assetDisplay::name). The file on disk and `path` (the registry
                           // key) never change - a rename is display-only.
  ScriptKind scriptKind = ScriptKind::Either; // scripts only: set for a compiled class, not saved to a project
  bool hasPreview = false; // scripts only: a compiled scene script that overrides preview, not saved to a project
};

// uuid<->path registry + serialize. Carries asset metadata only (no GPU resources, no GUI).
// ECS3DRender's GpuAssetCache resolves Model/Texture records to vke resources; the editor's
// AssetBrowserPanel renders the listing.
//
// A Prefab is the exception that carries its payload: the body travels inline (in the project file and
// the snapshot) rather than as a file on disk, because the authoritative server needs it to instantiate
// and may share no filesystem with the editor that made it. It is an opaque JSON blob threaded straight
// through serialize/pack, exactly like Script::m_fields. A ParticleEffect record works the same way, with the
// effect JSON as its body.
class AssetRegistry {
public:
  // First-wins: re-registering an existing path or an existing uuid keeps the original record. The one
  // exception is a Prefab or ParticleEffect, whose body is updated in place (keeping its uuid). A
  // ParticleEffect whose body does not load is refused.
  // A refused record is logged, or added to `refusals` when one is given.
  void registerAsset(const AssetRecord& record, RefusalLog* refusals = nullptr);

  // Set a record's display-name override (a display-only rename; the file on disk and `path` - the
  // registry key - are untouched, so name-keyed prefabs/scenes keep their identity). No-op for an unknown
  // uuid. Bumps the version so cached views refresh.
  void renameAsset(const uuids::uuid& uuid, const std::string& displayName);

  // Drop a record by uuid, also clearing its `path` key (so a name-keyed prefab name frees up for reuse).
  // No-op for an unknown uuid. References to it dangle by design - lookups already null-tolerate a missing
  // uuid. Bumps the version.
  void removeAsset(const uuids::uuid& uuid);

  // Returns true when the record exists and its kind or preview flag changed.
  bool setScriptKind(const uuids::uuid& uuid, ScriptKind kind, bool hasPreview = false);

  // Drop all records (used when (re)loading a project / applying a fresh snapshot).
  void clear();

  [[nodiscard]] const AssetRecord* getByUUID(const uuids::uuid& uuid) const;

  // Like getByUUID, but only returns the record when it is also of the given type - nullptr for an
  // unknown uuid or one whose record is a different AssetType (e.g. a texture uuid where a model is
  // expected). Lets a caller that assigns an asset by uuid reject a wrong-typed one in one call rather
  // than checking the type itself.
  [[nodiscard]] const AssetRecord* getByUUIDOfType(const uuids::uuid& uuid, AssetType type) const;

  [[nodiscard]] const AssetRecord* getByPath(const std::string& path) const;

  [[nodiscard]] bool isPathOwnedByOther(const std::string& path, const uuids::uuid& self) const;

  [[nodiscard]] const std::unordered_map<uuids::uuid, AssetRecord>& getAssets() const;

  // The parsed body of a Prefab record, ready for ObjectManager::instantiate. Returns a null json when
  // the uuid isn't a registered prefab or its body is empty/malformed, so callers skip rather than throw.
  [[nodiscard]] nlohmann::json getPrefabBody(const uuids::uuid& uuid) const;

  // The parsed effect of a ParticleEffect record, cached per uuid against the body string it came from.
  // Null for an unknown uuid, a record of another type or a body that does not load, so callers skip. The
  // cache is mutated here, so this const method is not thread-safe, like the rest of the registry.
  [[nodiscard]] std::shared_ptr<const ParticleEffect> particleEffect(const uuids::uuid& uuid) const;

  // Monotonically incremented by registerAsset and clear. Consumers can cache
  // derived views and invalidate when this value changes.
  [[nodiscard]] size_t getVersion() const;

  [[nodiscard]] nlohmann::json serialize() const;

  // A prefab or particle effect whose body no longer loads is refused here, so it is dropped on the next save.
  void loadFromJSON(const nlohmann::json& assetsData);

  // Binary equivalents of serialize()/loadFromJSON for the network snapshot. Like serialize(), pack()
  // only writes the flat file assets (Model/Texture/Script/Prefab/ParticleEffect/Terrain/Audio); Scene records belong to the
  // SceneManager.
  void pack(net::Message& message) const;

  void unpack(net::MessageReader& messageReader);

private:
  struct ParsedEffect {
    std::string body;
    std::shared_ptr<const ParticleEffect> effect;
  };

  std::unordered_map<uuids::uuid, AssetRecord> m_assets;

  mutable std::unordered_map<uuids::uuid, ParsedEffect> m_effectCache;

  std::unordered_map<std::string, uuids::uuid> m_loadedPaths;

  size_t m_version = 0;
};



#endif //ASSETREGISTRY_H
