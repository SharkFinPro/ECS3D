#include "SceneScriptsPanel.h"
#include "AssetDragDrop.h"
#include "MixedFields.h"
#include "ScenePreviewControl.h"
#include "SceneScriptsPanelLogic.h"
#include "components/ScriptEditor.h"
#include <assets/AssetRegistry.h>
#include <assets/ScriptClassAssets.h>
#include <ScriptFaultView.h>
#include <scenes/SceneAsset.h>
#include <scenes/SceneManager.h>
#include <scenes/SceneScriptEdits.h>
#include <imgui.h>
#include <imgui_internal.h>
#include <algorithm>
#include <cfloat>
#include <cstddef>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {
  constexpr const char* addPopupName = "##addSceneScript";
}

void SceneScriptsPanel::setAssetRegistry(const AssetRegistry* registry)
{
  m_assetRegistry = registry;
}

void SceneScriptsPanel::setPreview(const ScenePreviewControl* control, PreviewToggleCallback toggle,
                                   PreviewTimeCallback time)
{
  m_preview = control;
  m_previewToggle = std::move(toggle);
  m_previewTime = std::move(time);
}

void SceneScriptsPanel::setSceneStopped(const bool stopped)
{
  m_sceneStopped = stopped;
}

void SceneScriptsPanel::setScriptFaults(const ScriptFaultView* faults)
{
  m_faults = faults;
}

void SceneScriptsPanel::setAssetCache(std::shared_ptr<GpuAssetCache> cache)
{
  m_assetCache = std::move(cache);
}

void SceneScriptsPanel::setSceneManager(const SceneManager* sceneManager)
{
  m_sceneManager = sceneManager;
}

void SceneScriptsPanel::setSceneEditCallback(SceneEditCallback callback)
{
  m_sceneEditCallback = std::move(callback);
}

void SceneScriptsPanel::setFieldEditCallback(SceneEditCallback callback)
{
  m_fieldEditCallback = std::move(callback);
}

void SceneScriptsPanel::setFieldGestureCallback(FieldGestureCallback callback)
{
  m_fieldGestureCallback = std::move(callback);
}

void SceneScriptsPanel::setEditable(const bool editable)
{
  m_editable = editable;
}

void SceneScriptsPanel::open()
{
  m_open = true;
  m_focusRequested = true;
}

bool SceneScriptsPanel::isOpen() const
{
  return m_open;
}

void SceneScriptsPanel::setOpen(const bool open)
{
  m_open = open;
}

void SceneScriptsPanel::send(const nlohmann::json& edit) const
{
  if (m_editable && m_sceneEditCallback)
  {
    m_sceneEditCallback(edit);
  }
}

void SceneScriptsPanel::sendFields(const std::string& className, const nlohmann::json& fields) const
{
  if (m_editable && m_fieldEditCallback)
  {
    m_fieldEditCallback(replication::buildSetSceneScriptFields(className, fields));
  }
}

void SceneScriptsPanel::sendStructural(const nlohmann::json& edit, const SceneAsset& scene)
{
  if (m_structuralPending)
  {
    return;
  }

  m_structuralGate.begin(classOrder(&scene));
  m_structuralPending = true;
  send(edit);
}

std::vector<std::string> SceneScriptsPanel::classOrder(const SceneAsset* scene)
{
  std::vector<std::string> order;

  if (scene)
  {
    for (const auto& script : scene->getScripts())
    {
      order.push_back(script->getClassName());
    }
  }

  return order;
}

void SceneScriptsPanel::syncSceneTracking(const std::shared_ptr<SceneAsset>& scene)
{
  // A copy belongs to the scene it was started in; keep it from landing on another scene's script.
  const auto sceneUUID = scene ? std::optional(scene->getUUID()) : std::nullopt;
  if (sceneUUID != m_sceneUUID)
  {
    m_fieldEdits.clear();
    m_structuralGate.clear();
    m_sceneUUID = sceneUUID;
  }

  m_structuralPending = m_structuralGate.blocked(classOrder(scene.get()));
}

void SceneScriptsPanel::displayGui()
{
  const auto scene = m_sceneManager ? m_sceneManager->getCurrentScene() : nullptr;
  syncSceneTracking(scene);

  if (m_open)
  {
    if (m_focusRequested)
    {
      ImGui::SetNextWindowFocus();
      m_focusRequested = false;
    }

    bool stayOpen = true;
    if (ImGui::Begin(sceneScriptsWindowName, &stayOpen))
    {
      displayContents(scene.get());
    }

    ImGui::End();

    if (!stayOpen)
    {
      setOpen(false);
    }
  }

  // Runs while the window is collapsed, hidden behind another tab or closed, so a gesture still ends.
  flushFieldEdits(scene.get());

  if (!m_open)
  {
    m_fieldEdits.clear();
  }
}

void SceneScriptsPanel::displayContents(const SceneAsset* scene)
{
  if (!scene)
  {
    ImGui::TextDisabled("No scene loaded.");
    return;
  }

  displayAddControls(*scene);

  if (scene->getScripts().empty())
  {
    ImGui::TextDisabled("This scene has no scene scripts.");
  }

  // Edits change the list when the server answers, not this frame, so indexing the list here is safe.
  for (std::size_t i = 0; i < scene->getScripts().size(); ++i)
  {
    displayRow(*scene, i);
  }

  if (m_editable)
  {
    displayDropTarget(*scene);
  }
}

void SceneScriptsPanel::displayArrowButton(const SceneAsset& scene, const std::size_t index, const bool up)
{
  const auto target = sceneScriptPanel::reorderTarget(index, scene.getScripts().size(), up);

  ImGui::BeginDisabled(!target);
  if (ImGui::ArrowButton(up ? "##up" : "##down", up ? ImGuiDir_Up : ImGuiDir_Down) && target)
  {
    sendStructural(replication::buildReorderSceneScript(scene.getScripts()[index]->getClassName(), *target), scene);
  }
  ImGui::EndDisabled();
}

void SceneScriptsPanel::displayRow(const SceneAsset& scene, const std::size_t index)
{
  const auto& script = scene.getScripts()[index];
  const std::string className = script->getClassName();

  ImGui::PushID(className.c_str());
  ImGui::Separator();

  ImGui::BeginDisabled(!m_editable || m_structuralPending);

  displayArrowButton(scene, index, true);
  ImGui::SameLine();
  displayArrowButton(scene, index, false);

  ImGui::SameLine();
  ImGui::TextUnformatted(className.c_str());

  ImGui::SameLine();
  if (ImGui::SmallButton("Remove"))
  {
    m_fieldEdits.erase(className);
    sendStructural(replication::buildRemoveSceneScript(className), scene);
  }

  ImGui::EndDisabled();

  if (const auto* fault = m_faults ? m_faults->faultOf(scene.getUUID(), className) : nullptr)
  {
    drawScriptFaultLine(scriptFaultText::inspectorLine(*fault));
  }

  displayPreviewControls(scene, className);

  ImGui::BeginDisabled(!m_editable);

  const nlohmann::json* shown = m_fieldEdits.shown(className);
  nlohmann::json fields = shown ? *shown : script->getFields();
  if (drawScriptFieldWidgets(fields, MixedFields{}, scene.getObjectManager().get(), m_assetRegistry,
                             m_assetCache))
  {
    m_fieldEdits.edit(className, std::move(fields), script->getFields(), ImGui::GetActiveID());
  }

  ImGui::EndDisabled();
  ImGui::PopID();
}

void SceneScriptsPanel::displayPreviewControls(const SceneAsset& scene, const std::string& className)
{
  if (!m_preview || !m_assetRegistry || !hasScenePreview(*m_assetRegistry, className))
  {
    return;
  }

  bool on = m_preview->isOn(scene.getUUID(), className);

  ImGui::BeginDisabled(!m_editable || !m_sceneStopped);
  if (ImGui::Checkbox("Preview", &on))
  {
    m_previewToggle(scene.getUUID(), className, on);
  }
  ImGui::EndDisabled();

  if (!m_sceneStopped && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
  {
    ImGui::SetTooltip("Stop the scene to preview.");
  }

  if (!m_preview->isOn(scene.getUUID(), className))
  {
    return;
  }

  float time = m_preview->time();
  ImGui::SameLine();
  ImGui::SetNextItemWidth(-FLT_MIN);
  if (ImGui::SliderFloat("##previewTime", &time, 0.0f, 1.0f, "Time %.2f", ImGuiSliderFlags_AlwaysClamp))
  {
    m_previewTime(time);
  }
}

void SceneScriptsPanel::displayAddControls(const SceneAsset& scene)
{
  ImGui::BeginDisabled(!m_editable || m_structuralPending);

  if (ImGui::Button("Add Scene Script"))
  {
    ImGui::OpenPopup(addPopupName);
  }

  if (ImGui::BeginPopup(addPopupName))
  {
    const auto classes = m_assetRegistry
      ? sceneScriptPanel::availableClasses(*m_assetRegistry, scene.getScripts())
      : std::vector<std::string>{};

    if (classes.empty())
    {
      ImGui::TextDisabled("No script assets left to add.");
    }

    for (const auto& className : classes)
    {
      if (ImGui::Selectable(className.c_str()))
      {
        sendStructural(replication::buildAddSceneScript(className), scene);
      }
    }

    ImGui::EndPopup();
  }

  ImGui::EndDisabled();
}

void SceneScriptsPanel::displayDropTarget(const SceneAsset& scene)
{
  const ImRect windowRect = ImGui::GetCurrentWindow()->Rect();
  if (!ImGui::BeginDragDropTargetCustom(windowRect, ImGui::GetID("##sceneScriptsDrop")))
  {
    return;
  }

  if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(assetDragDrop::script))
  {
    const std::string uuidStr(static_cast<const char*>(payload->Data), static_cast<std::size_t>(payload->DataSize));
    const auto parsed = uuids::uuid::from_string(uuidStr);
    const auto* record = parsed && m_assetRegistry ? m_assetRegistry->getByUUIDOfType(*parsed, AssetType::Script)
                                                   : nullptr;
    if (record && !usableOnScene(*record))
    {
      record = nullptr;
    }

    if (record && !record->className.empty() && !replication::sceneScriptIndex(scene, record->className))
    {
      sendStructural(replication::buildAddSceneScript(record->className), scene);
    }
  }

  ImGui::EndDragDropTarget();
}

void SceneScriptsPanel::flushFieldEdits(const SceneAsset* scene)
{
  const auto replicatedFor = [scene](const std::string& className) -> const nlohmann::json* {
    const auto index = scene ? replication::sceneScriptIndex(*scene, className) : std::nullopt;
    return index ? &scene->getScripts()[*index]->getFields() : nullptr;
  };

  // A closed panel draws no widget, so nothing of its own can still be held.
  const auto update = m_fieldEdits.poll(replicatedFor, m_open ? ImGui::GetActiveID() : 0);

  for (const auto& [className, fields] : update.sends)
  {
    sendFields(className, fields);
  }

  for (const auto& gesture : update.finished)
  {
    if (m_fieldGestureCallback && m_sceneUUID)
    {
      m_fieldGestureCallback(*m_sceneUUID, gesture);
    }
  }
}
