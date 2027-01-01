#ifndef ASSETCREATEFLOW_H
#define ASSETCREATEFLOW_H

#include "AssetNaming.h"
#include "DroppedFiles.h"
#include "ModelImportCheck.h"
#include <AssetImport.h>
#include <assets/AssetRegistry.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <uuid.h>

// The decisions behind the asset browser's create-and-name modal: the pending request, name validation, the
// addAsset blob per type and the scene activated after a create. The panel draws, copies and writes files.
class AssetCreateFlow {
public:
  enum class Type { None, Model, Texture, Scene, Script, Prefab, ParticleEffect, Audio, PhysicsMaterial };

  // A model/texture/audio import or scene/script/prefab/particle effect/physics material creation awaiting a name.
  struct PendingAsset {
    Type type = Type::None;
    std::string sourcePath; // the picked file, for Model/Texture/Audio
    char name[128] = {};
  };

  using FileExists = std::function<bool(const std::string& name)>;

  // New scripts go in the project's own scripts/ folder. Needs a project folder.
  [[nodiscard]] static std::filesystem::path scriptDirectory(const std::filesystem::path& projectRoot)
  {
    return projectRoot / "scripts";
  }

  // An import onto a path the registry already names keeps that record and its uuid: only its content changed.
  [[nodiscard]] static bool keepsRecord(const AssetRegistry& registry, const std::string& importedPath)
  {
    return registry.getByPath(importedPath) != nullptr;
  }

  [[nodiscard]] static bool nameIsValid(const std::string& name)
  {
    return !name.empty() && std::ranges::none_of(name, [](const char c) {
      return c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|';
    });
  }

  [[nodiscard]] static bool writesFiles(const Type type)
  {
    return type == Type::Model || type == Type::Texture || type == Type::Script || type == Type::Audio;
  }

  // For the types that import a file: Model, Texture and Audio.
  [[nodiscard]] static ImportKind importKindOf(const Type type)
  {
    switch (type)
    {
      case Type::Texture: return ImportKind::texture;
      case Type::Audio: return ImportKind::audio;
      case Type::Model:
      default: return ImportKind::model;
    }
  }

  // Replaces the pending request and asks for the modal to open.
  void begin(const Type type, const std::string& sourcePath, const std::string& defaultName)
  {
    m_pending = {};
    m_pending.type = type;
    m_pending.sourcePath = sourcePath;
    std::strncpy(m_pending.name, defaultName.c_str(), sizeof(m_pending.name) - 1);
    m_error.clear();
    m_clashTarget.clear();
    m_openRequested = true;
  }

  // The import's target exists, so the form asks what to do. Editing the name withdraws the question.
  void holdClash(const std::string& target, const bool replaceable)
  {
    m_clashTarget = target;
    m_clashReplaceable = replaceable;
    m_clashName = m_pending.name;
    m_error.clear();
  }

  // The existing file or folder being asked about, or empty.
  [[nodiscard]] std::string clashTarget() const
  {
    return m_clashName == m_pending.name ? m_clashTarget : std::string();
  }

  // True once per begin().
  [[nodiscard]] bool takeOpenRequest()
  {
    return std::exchange(m_openRequested, false);
  }

  [[nodiscard]] PendingAsset& pending()
  {
    return m_pending;
  }

  [[nodiscard]] const PendingAsset& pending() const
  {
    return m_pending;
  }

  [[nodiscard]] const std::string& error() const
  {
    return m_error;
  }

  // Checks the typed name, leaving the reason in error() when it is refused. fileExists reports whether a
  // script file of that name is already on disk, and is asked only when the registry has not already refused.
  [[nodiscard]] bool validate(const AssetRegistry& registry, const FileExists& fileExists)
  {
    const std::string name = m_pending.name;

    if (!nameIsValid(name))
    {
      m_error = "Enter a valid name (no path characters).";
    }
    else if (m_pending.type == Type::Script &&
             (assetNaming::isNameTaken(registry, AssetType::Script, name) || (fileExists && fileExists(name))))
    {
      m_error = "A script named " + name + " already exists.";
    }
    else if (sharesSceneNames(m_pending.type) && assetNaming::isNameTaken(registry, AssetType::Prefab, name))
    {
      m_error = "A scene, prefab, particle effect or physics material named " + name + " already exists.";
    }
    else
    {
      return true;
    }

    return false;
  }

  // Checks the picked file of a model or audio import, leaving the reason in error() when it is refused. The
  // dialog offers "All files", so a sound is judged by extension; a model's file is read. Other types pass.
  [[nodiscard]] bool validateSource()
  {
    std::optional<std::string> reason;
    if (m_pending.type == Type::Model)
    {
      reason = modelImportCheck::refusalReason(std::filesystem::path(m_pending.sourcePath));
    }
    else if (m_pending.type == Type::Audio &&
             droppedFiles::importKind(pathFromUtf8(m_pending.sourcePath.c_str())) != ImportKind::audio)
    {
      reason = unsupportedSoundReason();
    }

    if (reason)
    {
      m_error = *reason + " Pick a different file.";
    }

    return !reason.has_value();
  }

  // Whether the question about clashTarget() may offer Replace.
  [[nodiscard]] bool clashReplaceable() const
  {
    return m_clashReplaceable;
  }

  // The addAsset blob for an imported file.
  [[nodiscard]] static nlohmann::json importedAssetJson(const uuids::uuid& assetUUID, const std::string& path,
                                                        const ImportKind kind)
  {
    return { { "assetType", importedAssetType(kind) },
             { "uuid", uuids::to_string(assetUUID) }, { "path", path } };
  }

  // The addAsset blob for the pending request. importedPath is the project-relative path an imported file
  // was copied to; prefabObjectUUID names the object in a new prefab's body.
  [[nodiscard]] nlohmann::json addAssetJson(const uuids::uuid& assetUUID, const std::string& importedPath,
                                            const std::string& prefabObjectUUID) const
  {
    const std::string uuid = uuids::to_string(assetUUID);
    const std::string name = m_pending.name;

    switch (m_pending.type)
    {
      case Type::Model:
        return importedAssetJson(assetUUID, importedPath, ImportKind::model);
      case Type::Texture:
        return importedAssetJson(assetUUID, importedPath, ImportKind::texture);
      case Type::Audio:
        return importedAssetJson(assetUUID, importedPath, ImportKind::audio);
      case Type::Scene:
        return { { "assetType", "scene" }, { "uuid", uuid }, { "name", name } };
      case Type::Prefab:
        return { { "assetType", "prefab" }, { "uuid", uuid }, { "name", name },
                 { "body", assetNaming::emptyPrefabBody(name, prefabObjectUUID) } };
      case Type::ParticleEffect:
        return { { "assetType", "particleEffect" }, { "uuid", uuid }, { "name", name },
                 { "body", assetNaming::defaultParticleEffectBody() } };
      case Type::PhysicsMaterial:
        return { { "assetType", "physicsMaterial" }, { "uuid", uuid }, { "name", name },
                 { "body", assetNaming::defaultPhysicsMaterialBody() } };
      case Type::Script:
        return { { "assetType", "script" }, { "uuid", uuid }, { "path", "scripts/" + name + ".cs" },
                 { "className", name } };
      case Type::None:
        break;
    }

    return {};
  }

  // The asset was created and sent. A scene is remembered for takeSceneToActivate().
  void committed(const uuids::uuid& assetUUID)
  {
    if (m_pending.type == Type::Scene)
    {
      m_sceneToActivate = assetUUID;
    }

    m_pending = {};
    m_clashTarget.clear();
  }

  // The request stays, so the form remains open for another try.
  void commitFailed(const std::string& message)
  {
    m_error = message;
  }

  void cancel()
  {
    m_pending = {};
    m_clashTarget.clear();
  }

  // The scene committed() remembered, once. A newly created scene becomes the active one, but not from the
  // commit: that runs inside the create popup's error boundary, and a throw from the load would leave a
  // created-and-sent scene looking like a failed create - with the form still open, so pressing Create
  // again would mint a second one. The caller fires it once the commit can no longer fail.
  [[nodiscard]] std::optional<uuids::uuid> takeSceneToActivate()
  {
    return std::exchange(m_sceneToActivate, std::nullopt);
  }

private:
  // The types whose assets are told apart by name alone, so one name serves them all.
  [[nodiscard]] static bool sharesSceneNames(const Type type)
  {
    return type == Type::Prefab || type == Type::Scene || type == Type::ParticleEffect ||
           type == Type::PhysicsMaterial;
  }

  [[nodiscard]] static std::string unsupportedSoundReason()
  {
    std::string formats;
    for (const auto extension : audioImportExtensions)
    {
      formats += (formats.empty() ? "" : ", ") + std::string(extension);
    }

    return "This file is not a supported sound (" + formats + ").";
  }

  [[nodiscard]] static const char* importedAssetType(const ImportKind kind)
  {
    switch (kind)
    {
      case ImportKind::model: return "model";
      case ImportKind::texture: return "texture";
      case ImportKind::audio: return "audio";
    }

    return "";
  }

  PendingAsset m_pending;
  bool m_openRequested = false;
  std::string m_error;
  std::string m_clashTarget;
  std::string m_clashName;
  bool m_clashReplaceable = true;
  std::optional<uuids::uuid> m_sceneToActivate;
};

#endif //ASSETCREATEFLOW_H
