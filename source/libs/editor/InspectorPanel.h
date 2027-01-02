#ifndef INSPECTORPANEL_H
#define INSPECTORPANEL_H

#include <edits/EditCommand.h>
#include <nlohmann/json_fwd.hpp>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <uuid.h>
#include <vector>

class ObjectManager;
class AssetRegistry;
enum class AssetType;
class Component;
class ComponentRegistry;
class ComponentEditor;
class GpuAssetCache;
class ModelPreview;
class EditorSelection;
class ObjectInspector;
class AssetInspector;

// The editor's inspector panel, a per-kind dispatcher: it owns the window, the empty state, and
// dispatches on the shared EditorSelection's kind - the Object kind to ObjectInspector, the Asset kind
// to AssetInspector. The object edit callbacks + ComponentEditor are handed straight to ObjectInspector.
class InspectorPanel {
public:
  using EditCallback = std::function<void(const uuids::uuid& objectUUID, const std::shared_ptr<Component>& component)>;
  using SceneEditCallback = std::function<void(const nlohmann::json& edit)>;
  using EditCommittedCallback = std::function<void(const uuids::uuid& objectUUID,
                                                   const nlohmann::json& before,
                                                   const nlohmann::json& after)>;
  using MultiEditCommittedCallback = std::function<void(std::vector<edits::EditCommand> commands)>;

  InspectorPanel(std::shared_ptr<ComponentEditor> componentEditor,
                 std::shared_ptr<ComponentRegistry> componentRegistry,
                 std::shared_ptr<GpuAssetCache> assetCache);

  ~InspectorPanel();

  void setModelPreview(std::shared_ptr<ModelPreview> preview);

  // The shared selection slot owned by EditorApp (same instance the object tree + viewport picking
  // write): the panel dispatches on its kind and the highlight derives from it.
  void setSelection(std::shared_ptr<EditorSelection> selection);

  // Used both to resolve an Asset selection to its record (and clear it when the asset leaves the
  // registry) and by the object inspector's script drop zone.
  void setAssetRegistry(const AssetRegistry* registry);

  void setEditable(bool editable);

  void setEditCallback(EditCallback callback);

  // The object inspector's finished-edit pair: a whole continuous edit (a slider drag) arrives once, as
  // the value before it and the value it settled on, rather than per frame like setEditCallback.
  void setEditCommittedCallback(EditCommittedCallback callback);

  void setMultiEditCommittedCallback(MultiEditCommittedCallback callback);

  void setGestureEndedCallback(std::function<void()> callback);

  // See ObjectInspector::setEditHeldCallback.
  void setEditHeldCallback(std::function<void()> callback);

  void setSceneEditCallback(SceneEditCallback callback);

  // Forwarded to the asset inspector's scene view (same callback the asset browser uses).
  void setLoadSceneCallback(std::function<void(const uuids::uuid& sceneUUID)> callback);

  // Forwarded to the asset inspector's rename field (a display-name override; EditorApp applies locally
  // and sends a renameAsset op).
  void setRenameAssetCallback(std::function<void(const uuids::uuid& assetUUID, const std::string& displayName)> callback);

  // Forwarded to the asset inspector's delete flow: the remove op (local apply + removeAsset) and the
  // reference-count query the confirmation modal shows.
  void setRemoveAssetCallback(std::function<void(const uuids::uuid& assetUUID)> callback);

  void setAssetReferenceCountCallback(std::function<int(const uuids::uuid& assetUUID)> callback);

  // Forwarded to the asset inspector's editable prefab body: a prefab body edit (re-register under the
  // existing name to update the body in place, keeping the uuid).
  void setUpdatePrefabBodyCallback(std::function<void(const uuids::uuid& assetUUID, const std::string& name,
                                                      const std::string& body)> callback);

  // Forwarded to the asset inspector: one call per finished edit of a physics material or a ragdoll.
  void setAssetBodyCallback(const std::function<void(AssetType type, const uuids::uuid& assetUUID,
                                                     const std::string& name, const std::string& body)>& callback);

  // Forwarded to the asset inspector's particle effect editor: the preview updates the local registry only; the
  // commit records the one history entry and sends the edit.
  void setParticleEffectCallbacks(
    std::function<void(const uuids::uuid& assetUUID, const std::string& name, const std::string& body)> preview,
    std::function<void(const uuids::uuid& assetUUID, const std::string& name, const std::string& before,
                       const std::string& after)> commit);

  // Sends and records whatever the inspectors still hold: a component gesture, a typed name, a prefab body and a
  // particle effect preview.
  void commitPendingEdit();

  // True while the view holds an edit that has not been sent: a particle effect preview, or a gesture on a component
  // that is sent once.
  [[nodiscard]] bool hasUnsentEdit() const;

  // objectManager may be null (no scene loaded yet): the window is still drawn (empty) so it stays
  // present/dockable instead of popping in and out. activeSceneUUID is the currently loaded scene, used
  // by the scene inspector's is-active indicator (nullopt when no scene is loaded).
  void displayGui(const ObjectManager* objectManager, const std::optional<uuids::uuid>& activeSceneUUID);

  // Whether the scene is stopped; scene deletion is only offered then.
  void setSceneStopped(bool stopped);

  // The objects to highlight in the viewport: the whole object selection when the object inspector's
  // Highlight toggle is on, else empty (also empty for the None/Asset kinds).
  [[nodiscard]] std::span<const uuids::uuid> getHighlightUUIDs() const;

  // See ObjectInspector::editedObjects.
  [[nodiscard]] std::vector<uuids::uuid> editedObjects() const;

  // Once a frame, after displayGui or in place of it: releases what the panel did not draw.
  void endFrame();

private:
  std::shared_ptr<EditorSelection> m_selection;

  const AssetRegistry* m_assetRegistry = nullptr;

  std::unique_ptr<ObjectInspector> m_objectInspector;
  std::unique_ptr<AssetInspector> m_assetInspector;

  // The registry version last checked for a stale asset selection. Re-validation only runs when the
  // registry changes (matching the asset browser's cache gating).
  size_t m_lastAssetRegistryVersion = SIZE_MAX;
};

#endif //INSPECTORPANEL_H
