#ifndef SCENESCRIPTSPANEL_H
#define SCENESCRIPTSPANEL_H

#include "SceneScriptsPanelLogic.h"
#include <nlohmann/json.hpp>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include <uuid.h>

class AssetRegistry;
class GpuAssetCache;
class SceneAsset;
class SceneManager;
class ScenePreviewControl;
class ScriptFaultView;

// The window's ImGui name: the tab shows "Scripts" while the id stays "Scene Scripts", so docking, minimum sizes
// and the layout find it by the part after the ###. Every caller that names the window uses this constant.
inline constexpr const char* sceneScriptsWindowName = "Scripts###Scene Scripts";

// The editor's "Scene Scripts" window: the current scene's ordered script list, with add, remove, reorder
// and exposed-field editing. It sends the scene-script sceneEdit ops through the scene-edit callback and
// leaves applying them to the server's rebroadcast, like every other structural edit.
class SceneScriptsPanel {
public:
  using SceneEditCallback = std::function<void(const nlohmann::json& edit)>;
  using FieldGestureCallback = std::function<void(const uuids::uuid& sceneUUID,
                                                  const sceneScriptPanel::FieldEditTracker::Gesture& gesture)>;

  using PreviewToggleCallback = std::function<void(const uuids::uuid& sceneUUID, const std::string& className,
                                                   bool on)>;
  using PreviewTimeCallback = std::function<void(float time)>;

  void setAssetRegistry(const AssetRegistry* registry);

  // The control is only read here; the callbacks change it.
  void setPreview(const ScenePreviewControl* control, PreviewToggleCallback toggle, PreviewTimeCallback time);

  void setSceneStopped(bool stopped);

  // Read each frame to mark the stopped scripts.
  void setScriptFaults(const ScriptFaultView* faults);

  void setAssetCache(std::shared_ptr<GpuAssetCache> cache);

  void setSceneManager(const SceneManager* sceneManager);

  void setSceneEditCallback(SceneEditCallback callback);

  // Field values go out on every change through this one, which records no undo entry...
  void setFieldEditCallback(SceneEditCallback callback);

  // ...and the gesture-ended callback reports the whole change once, for the history.
  void setFieldGestureCallback(FieldGestureCallback callback);

  void setEditable(bool editable);

  void displayGui();

  // Shows the panel and asks ImGui to focus it, matching the Console's Window-menu behavior.
  void open();

  [[nodiscard]] bool isOpen() const;

  void setOpen(bool open);

private:
  const AssetRegistry* m_assetRegistry = nullptr;
  std::shared_ptr<GpuAssetCache> m_assetCache;
  const SceneManager* m_sceneManager = nullptr;
  SceneEditCallback m_sceneEditCallback;
  SceneEditCallback m_fieldEditCallback;
  FieldGestureCallback m_fieldGestureCallback;
  const ScenePreviewControl* m_preview = nullptr;
  const ScriptFaultView* m_faults = nullptr;
  PreviewToggleCallback m_previewToggle;
  PreviewTimeCallback m_previewTime;

  bool m_sceneStopped = true;
  bool m_editable = true;
  bool m_open = true;
  bool m_focusRequested = false;

  std::optional<uuids::uuid> m_sceneUUID;

  sceneScriptPanel::FieldEditTracker m_fieldEdits;
  sceneScriptPanel::StructuralEditGate m_structuralGate;
  bool m_structuralPending = false;

  void sendStructural(const nlohmann::json& edit, const SceneAsset& scene);

  void send(const nlohmann::json& edit) const;

  void sendFields(const std::string& className, const nlohmann::json& fields) const;

  void syncSceneTracking(const std::shared_ptr<SceneAsset>& scene);

  void displayContents(const SceneAsset* scene);

  void displayRow(const SceneAsset& scene, std::size_t index);

  void displayPreviewControls(const SceneAsset& scene, const std::string& className);

  void displayArrowButton(const SceneAsset& scene, std::size_t index, bool up);

  void displayAddControls(const SceneAsset& scene);

  void displayDropTarget(const SceneAsset& scene);

  void flushFieldEdits(const SceneAsset* scene);

  [[nodiscard]] static std::vector<std::string> classOrder(const SceneAsset* scene);
};

#endif //SCENESCRIPTSPANEL_H
