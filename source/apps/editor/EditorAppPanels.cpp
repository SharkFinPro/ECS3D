#include "EditorApp.h"
#include <scenes/SceneManager.h>
#include <scenes/SceneAsset.h>
#include <objects/ObjectManager.h>
#include <objects/CameraSelection.h>
#include <RenderSystem.h>
#include <AssetDisplay.h>
#include <EditorTheme.h>
#include <GpuAssetCache.h>
#include <ProjectErrorList.h>
#include <assets/AssetRegistry.h>
#include <GuiComponents.h>
#include <PlayControls.h>
#include <SceneStatusLayout.h>
#include <ViewportGizmo.h>
#include <Gizmo.h>
#include <EditorGizmoSettings.h>
#include <EditorViewportSettings.h>
#include <SettingsStore.h>
#include <objects/components/Component.h>
#include <objects/components/Camera.h>
#include <objects/components/PlayerController.h>
#include <objects/components/Script.h>
#include <PlayerSlots.h>
#include <NetClient.h>
#include <VulkanEngine/VulkanEngine.h>
#include <VulkanEngine/components/imGui/ImGuiInstance.h>
#include <VulkanEngine/components/renderingManager/RenderingManager.h>
#include <objects/Object.h>
#include <nlohmann/json.hpp>
#include <uuid.h>
#include <algorithm>
#include <cassert>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include <chrono>
#include <Log.h>
#include <terrain/TerrainStore.h>

namespace {
  // The scene's Camera objects as combo entries; picking one makes it the viewport's camera.
  void selectSceneCamera(ObjectManager* objectManager, std::optional<uuids::uuid>& viewCameraObject)
  {
    if (!objectManager)
    {
      return;
    }

    for (const auto& object : objectManager->getAllObjects())
    {
      if (!object->getComponent<Camera>(ComponentType::camera))
      {
        continue;
      }

      const auto uuid = object->getUUID();

      // Objects can share a name, so the uuid disambiguates the ImGui id.
      const std::string label = cameraLabel(*object) + "##" + uuids::to_string(uuid);

      if (ImGui::Selectable(label.c_str(), viewCameraObject == uuid))
      {
        viewCameraObject = uuid;
      }
    }
  }

  // How a player slot reads in the "Player" combo: its number, plus the owning object's name when exactly
  // one object holds that slot.
  std::string playerLabel(ObjectManager* objectManager, const int32_t slot)
  {
    std::string label = "Player " + std::to_string(slot);
    if (!objectManager)
    {
      return label;
    }

    std::string owner;
    int owners = 0;
    for (const auto& object : objectManager->getAllObjects())
    {
      const auto playerController = object->getComponent<PlayerController>(ComponentType::playerController);
      if (playerController && playerController->getPlayerSlot() == slot)
      {
        owner = object->getName();
        ++owners;
      }
    }

    return owners == 1 ? label + " (" + owner + ")" : label;
  }

  // The slots the "Player" combo offers: the scene's bindable ones, plus the slot already held if no object
  // names it.
  std::vector<int32_t> playerSelectorSlots(ObjectManager* objectManager, const int32_t currentSlot)
  {
    std::vector<int32_t> slots = objectManager ? playerSlotsInScene(*objectManager) : std::vector<int32_t>{};

    if (currentSlot >= 0 && std::ranges::find(slots, currentSlot) == slots.end())
    {
      slots.insert(std::ranges::upper_bound(slots, currentSlot), currentSlot);
    }

    return slots;
  }

  const char* sceneStatusLabel(const SceneStatus status)
  {
    return status == SceneStatus::running ? "Running"
         : status == SceneStatus::paused  ? "Paused"
                                          : "Stopped";
  }

  ImVec4 sceneStatusColor(const SceneStatus status)
  {
    return status == SceneStatus::running ? theme::sceneGreen
         : status == SceneStatus::paused  ? theme::scriptAmber
                                          : theme::t3;
  }

  // The Move/Rotate/Scale mode buttons: the active mode is drawn with the accent fill.
  // Named `viewportGizmo` rather than `gizmo` so it doesn't shadow the `gizmo::` namespace below.
  void displayGizmoModeButtons(ViewportGizmo& viewportGizmo)
  {
    constexpr float minimumModeButtonWidth = 52.0f;
    constexpr float modeButtonPaddingX = 8.0f;

    const float widestLabel = std::max({ ImGui::CalcTextSize("Move").x, ImGui::CalcTextSize("Rotate").x,
                                         ImGui::CalcTextSize("Scale").x });
    const float modeButtonWidth = uniformLabelButtonWidth(widestLabel, modeButtonPaddingX, minimumModeButtonWidth);

    const auto modeButton = [&](const char* label, const gizmo::Mode mode) {
      const bool active = viewportGizmo.mode() == mode;

      if (active)
      {
        ImGui::PushStyleColor(ImGuiCol_Button, theme::accent);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, theme::v4(60, 200, 224));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, theme::v4(60, 200, 224));
        ImGui::PushStyleColor(ImGuiCol_Text, theme::onAcc);
      }

      if (ImGui::Button(label, { modeButtonWidth, 0 }))
      {
        viewportGizmo.setMode(mode);
      }

      if (active)
      {
        ImGui::PopStyleColor(4);
      }
    };

    modeButton("Move", gizmo::Mode::translate);
    ImGui::SameLine();
    modeButton("Rotate", gizmo::Mode::rotate);
    ImGui::SameLine();
    modeButton("Scale", gizmo::Mode::scale);
  }
}

scriptFaultText::Owner EditorApp::scriptFaultOwner(const uuids::uuid& owner) const
{
  if (const auto scene = m_sceneManager->getCurrentScene())
  {
    if (scene->getUUID() == owner)
    {
      return { scene->getName(), true };
    }

    if (const auto object = scene->getObjectManager()->getObjectByUUID(owner))
    {
      return { object->getName(), false };
    }
  }

  return { uuids::to_string(owner), false };
}

std::string EditorApp::scriptFaultLine(const Component& component, const std::vector<uuids::uuid>& selected) const
{
  const auto* script = dynamic_cast<const Script*>(&component);
  const auto* owner = component.getOwner();
  const auto scene = m_sceneManager->getCurrentScene();

  // A prefab body's object can carry the uuid of a scene object, so the object itself must match.
  if (!script || !owner || !scene || scene->getObjectManager()->getObjectByUUID(owner->getUUID()).get() != owner)
  {
    return {};
  }

  if (selected.size() > 1)
  {
    return scriptFaultText::selectionLine(m_scriptFaults, selected, script->getClassName(),
                                          [this](const uuids::uuid& object) { return scriptFaultOwner(object); });
  }

  const auto* fault = m_scriptFaults.faultOf(owner->getUUID(), script->getClassName());
  return fault ? scriptFaultText::inspectorLine(*fault) : std::string();
}

void EditorApp::displayMessageLog()
{
  if (!ImGui::Begin("Project Errors"))
  {
    ImGui::End();
    return;
  }

  std::vector<projectErrorList::AssetFailure> failures;
  for (const auto& failed : m_assetCache->failedAssets())
  {
    const auto* record = m_assetRegistry->getByUUID(failed.uuid);
    failures.push_back({ assetDisplay::typeLabel(failed.type), record ? assetDisplay::name(*record) : failed.path,
                         failed.reason });
  }

  // Stopped scripts are listed like failing assets: from the current state, so Clear leaves them.
  auto messages = scriptFaultText::problemLines(m_scriptFaults.report(),
                                                [this](const uuids::uuid& owner) { return scriptFaultOwner(owner); });
  messages.insert(messages.end(), m_errorMessages.begin(), m_errorMessages.end());
  const auto lines = projectErrorList::lines(failures, messages);
  if (lines.empty())
  {
    // Mockup's reassuring empty state instead of a bare, blank panel.
    gc::successEmptyState("No problems detected");
    ImGui::End();
    return;
  }

  // Count badge + Clear on the header row. Clear drops the logged messages only; a failing asset stays listed
  // until it loads or is removed.
  gc::pill(std::to_string(lines.size()).c_str(), theme::t3);
  if (!m_errorMessages.empty())
  {
    ImGui::SameLine();
    if (ImGui::Button("Clear"))
    {
      m_errorMessages.clear();
    }
  }

  ImGui::Spacing();

  for (const auto& line : lines)
  {
    ImGui::TextWrapped("%s", line.c_str());
  }

  ImGui::End();
}

void EditorApp::displaySceneStatus()
{
  if (!ImGui::Begin("Scene Status"))
  {
    ImGui::End();
    return;
  }

  expirePlayerSlotRequest();

  ToolbarFlow flow(ImGui::GetContentRegionAvail().x);

  // A group's width is measured as drawn and used for the next frame's placement.
  std::size_t groupIndex = 0;
  const auto drawGroup = [&](const float gap, const auto& draw) {
    const std::size_t index = groupIndex++;
    assert(index < sceneStatusGroupCount);

    if (flow.place(m_sceneStatusGroupWidths[index], gap))
    {
      ImGui::SameLine(0.0f, gap);
    }

    ImGui::BeginGroup();
    draw();
    ImGui::EndGroup();

    m_sceneStatusGroupWidths[index] = ImGui::GetItemRectSize().x;
  };

  constexpr float groupGap = 8.0f;
  constexpr float optionsGap = 8.0f;

  drawGroup(groupGap, [&] { displayPlayControls(); });
  drawGroup(groupGap, [&] { displayCameraSelector(); });
  drawGroup(groupGap, [&] { displayGizmoModeControls(); });
  drawGroup(optionsGap, [&] { displayGizmoOptions(); });
  drawGroup(groupGap, [&] { displaySceneStatusOverflow(); });

  assert(groupIndex == sceneStatusGroupCount);

  // The scene name is the first thing to go when the row is short of room; the status stays.
  const float fullReadoutWidth = sceneReadoutWidth(true);
  const bool showSceneName = flow.fits(fullReadoutWidth, groupGap);
  const float readoutWidth = showSceneName ? fullReadoutWidth : sceneReadoutWidth(false);
  const bool readoutContinuesRow = flow.place(readoutWidth, groupGap);
  displaySceneReadout(readoutWidth, readoutContinuesRow, groupGap, showSceneName);

  updateSceneStatusMinimumSize(flow.rows());

  ImGui::End();
}

void EditorApp::updateSceneStatusMinimumSize(const int rows)
{
  const float contentScale = m_renderer->getWindow()->getContentScale();
  const float panelHeight = toolbarPanelHeight(rows, 0.0f, ImGui::GetStyle().WindowPadding.y,
                                               ImGui::GetFrameHeightWithSpacing());
  const float height = std::max(sceneStatusBaseMinimumHeight, panelHeight / contentScale);

  m_sceneStatusFloor = height;
  m_renderer->getImGuiInstance()->setDockedWindowMinimumSize("Scene Status", { 0.0f, height });
}

void EditorApp::displayPlayControls()
{
  const auto available = playControlsAvailability(m_sceneStatus, m_serverEditable);

  if (gc::iconButton("##play", gc::SecIcon::play, available.play, theme::sceneGreen))
  {
    // Until the server's snapshot of this editor's own project load arrives, the local store still holds the
    // terrain loaded from disk, so it cannot tell whether the server has the chunks yet.
    if (m_projectLoads.awaitingOwnLoad())
    {
      Log::warn(LogCategory::editor, "Play waits for the server to finish loading the project");
    }
    else if (const auto reason = terrain::incompleteTerrainReason(*m_terrainStore))
    {
      Log::warn(LogCategory::editor, *reason);
    }
    else
    {
      if (m_playHistory.requestStart())
      {
        clearUndoRedoPending();
      }

      sendSceneControl(net::SceneControlOp::start);
    }
  }

  ImGui::SameLine();
  if (gc::iconButton("##pause", gc::SecIcon::pause, available.pause, theme::scriptAmber))
  {
    sendSceneControl(net::SceneControlOp::pause);
  }

  ImGui::SameLine();
  if (gc::iconButton("##stop", gc::SecIcon::stop, available.stop, theme::danger))
  {
    if (m_playHistory.requestStop())
    {
      clearUndoRedoPending();
    }

    sendSceneControl(net::SceneControlOp::stop);
  }
}

namespace {
  constexpr float readoutNameGap = 14.0f;     // scene name -> divider
  constexpr float readoutDividerGap = 14.0f;  // divider -> dot block
  constexpr float readoutDotToLabel = 18.0f;  // dot block start -> label text
}

float EditorApp::sceneReadoutWidth(const bool withSceneName) const
{
  const auto scene = m_sceneManager->getCurrentScene();

  float width = readoutDividerGap + readoutDotToLabel + ImGui::CalcTextSize(sceneStatusLabel(m_sceneStatus)).x;
  if (scene && withSceneName)
  {
    width += ImGui::CalcTextSize(scene->getName().c_str()).x + readoutNameGap;
  }

  return width;
}

void EditorApp::displaySceneReadout(const float width, const bool continuesRow, const float gap,
                                    const bool withSceneName) const
{
  // Status readout (divider + dot/label + scene name), right-aligned to the panel edge so the play
  // buttons stay put on the left regardless of the readout's width.
  const char* label = sceneStatusLabel(m_sceneStatus);
  const ImVec4 dotCol = sceneStatusColor(m_sceneStatus);
  const auto scene = m_sceneManager->getCurrentScene();

  constexpr float nameGap = readoutNameGap;
  constexpr float dividerGap = readoutDividerGap;
  constexpr float dotToLabel = readoutDotToLabel;

  // Anchor to the right edge, but never overlap the previous group on a narrow panel.
  if (continuesRow)
  {
    ImGui::SameLine(0.0f, gap);
  }

  const float minimumX = ImGui::GetCursorPosX() + (continuesRow ? 4.0f : 0.0f);
  ImGui::SetCursorPosX(std::max(minimumX, ImGui::GetContentRegionMax().x - width));

  // Current scene name (muted) first, mirroring the mockup's toolbar.
  if (scene && withSceneName)
  {
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(theme::t3, "%s", scene->getName().c_str());
    ImGui::SameLine(0.0f, nameGap);
  }

  // Divider between the scene name and the status readout.
  const ImVec2 dp = ImGui::GetCursorScreenPos();
  const float frameH = ImGui::GetFrameHeight();
  ImGui::GetWindowDrawList()->AddLine(ImVec2(dp.x, dp.y + frameH * 0.2f),
                                      ImVec2(dp.x, dp.y + frameH * 0.8f), theme::u32(theme::line));
  ImGui::SetCursorScreenPos(ImVec2(dp.x + dividerGap, dp.y));

  // Status indicator dot + label (green running / amber paused / muted stopped).
  {
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float cy = p.y + ImGui::GetFrameHeight() * 0.5f;
    ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(p.x + 5.0f, cy), 4.0f, theme::u32(dotCol));
    ImGui::SetCursorScreenPos(ImVec2(p.x + dotToLabel, p.y));
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(theme::t2, "%s", label);

    if (scene && !withSceneName)
    {
      ImGui::SetItemTooltip("%s", scene->getName().c_str());
    }
  }
}

void EditorApp::displayCameraSelector()
{
  constexpr auto freeFlyLabel = "Editor Camera";

  const auto scene = m_sceneManager->getCurrentScene();
  const auto objectManager = scene ? scene->getObjectManager().get() : nullptr;

  // A view choice, not a scene edit, so this stays enabled on a read-only server.
  const std::string preview = cameraPreviewLabel(objectManager, m_viewCameraObject, freeFlyLabel);

  ImGui::AlignTextToFramePadding();
  ImGui::TextColored(theme::t2, "%s", "View");
  ImGui::SameLine();

  const ImGuiStyle& style = ImGui::GetStyle();
  ImGui::SetNextItemWidth(ImGui::CalcTextSize(freeFlyLabel).x + style.FramePadding.x * 2.0f +
                          ImGui::GetFrameHeight());
  if (ImGui::BeginCombo("##ViewCamera", preview.c_str()))
  {
    if (ImGui::Selectable(freeFlyLabel, !m_viewCameraObject))
    {
      m_viewCameraObject.reset();
    }

    selectSceneCamera(objectManager, m_viewCameraObject);

    ImGui::EndCombo();
  }
}

void EditorApp::displaySceneStatusOverflow()
{
  constexpr auto popupId = "##sceneStatusMore";

  if (ImGui::Button("...##sceneStatusMoreButton"))
  {
    ImGui::OpenPopup(popupId);
  }

  ImGui::SetItemTooltip("More: player, effect preview");

  if (ImGui::BeginPopup(popupId))
  {
    displayPlayerSelector();

    bool previewEffects = editorViewportSettings::readPreviewEffects(*m_settings);
    if (gc::accentCheckbox("Preview effects", &previewEffects))
    {
      editorViewportSettings::writePreviewEffects(*m_settings, previewEffects);
    }

    ImGui::EndPopup();
  }
}

void EditorApp::displayPlayerSelector()
{
  const auto scene = m_sceneManager->getCurrentScene();
  const auto objectManager = scene ? scene->getObjectManager().get() : nullptr;
  const auto slots = playerSelectorSlots(objectManager, m_playerSlot);

  const std::string preview = m_playerSlot >= 0 ? "Player " + std::to_string(m_playerSlot) : std::string("-");

  ImGui::AlignTextToFramePadding();
  ImGui::TextColored(theme::t2, "%s", "Player");
  ImGui::SameLine();

  // The server honors a possession request only on an edit-mode server, and answers one at a time.
  const bool canRequest = m_serverEditable && m_netClient->isConnected() && m_playerSlot >= 0
                       && !m_requestedPlayerSlot.has_value();

  ImGui::BeginDisabled(!canRequest);
  ImGui::SetNextItemWidth(115.0f);
  if (ImGui::BeginCombo("##PlayerSlot", preview.c_str()))
  {
    for (const int32_t slot : slots)
    {
      const std::string label = playerLabel(objectManager, slot) + "##slot" + std::to_string(slot);

      if (ImGui::Selectable(label.c_str(), slot == m_playerSlot) && slot != m_playerSlot)
      {
        requestPlayerSlot(slot);
      }
    }

    ImGui::EndCombo();
  }
  ImGui::EndDisabled();
}

void EditorApp::expirePlayerSlotRequest()
{
  if (!m_requestedPlayerSlot
      || std::chrono::steady_clock::now() - m_requestedPlayerSlotSince < playerSlotRequestTimeout)
  {
    return;
  }

  // The reply is a broadcast, so a connection whose queue overflowed or whose send failed can lose it.
  Log::warn(LogCategory::editor, "No answer to the request for player slot " + std::to_string(*m_requestedPlayerSlot)
    + "; giving up on it.");
  m_requestedPlayerSlot.reset();
}

void EditorApp::displayGizmoModeControls() const
{
  ImGui::BeginDisabled(!m_serverEditable);

  displayGizmoModeButtons(*m_viewportGizmo);

  ImGui::EndDisabled();
}

void EditorApp::displayGizmoOptions() const
{
  ImGui::BeginDisabled(!m_serverEditable);

  // Scale is always local (it's applied in the object's own axes), so the toggle would have nothing to
  // change there.
  const bool scaleMode = m_viewportGizmo->mode() == gizmo::Mode::scale;
  bool local = m_viewportGizmo->space() == gizmo::Space::local;

  ImGui::BeginDisabled(scaleMode);
  const bool spaceChanged = ImGui::Checkbox("Local", &local);
  const bool spaceHovered = ImGui::IsItemHovered();
  ImGui::EndDisabled();

  if (spaceChanged)
  {
    m_viewportGizmo->setSpace(local ? gizmo::Space::local : gizmo::Space::world);
  }

  if (scaleMode && spaceHovered)
  {
    ImGui::SetTooltip("Scale always uses the object's own axes.");
  }

  ImGui::SameLine(0.0f, 14.0f);

  bool snap = editorGizmoSettings::readSnapEnabled(*m_settings);
  if (ImGui::Checkbox("Snap", &snap))
  {
    editorGizmoSettings::writeSnapEnabled(*m_settings, snap);
  }

  ImGui::EndDisabled();
}
