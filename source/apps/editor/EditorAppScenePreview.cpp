#include "EditorApp.h"
#include <Log.h>
#include <NetClient.h>
#include <RenderSystem.h>
#include <ScenePreviewWire.h>
#include <SceneScriptsPanel.h>
#include <VulkanEngine/components/renderingManager/View.h>
#include <imgui.h>
#include <scenes/SceneAsset.h>
#include <scenes/SceneManager.h>
#include <scenes/SceneScriptEdits.h>
#include <string>

void EditorApp::setupScenePreviewControls()
{
  m_sceneScriptsPanel->setPreview(
    &m_scenePreview,
    [this](const uuids::uuid& sceneUUID, const std::string& className, const bool on) {
      applyScenePreview(on ? m_scenePreview.turnOn(sceneUUID, className) : m_scenePreview.turnOff());
    },
    [this](const float time) { applyScenePreview(m_scenePreview.setTime(time)); });
}

void EditorApp::updateScenePreview()
{
  if (!m_scenePreview.active())
  {
    return;
  }

  const auto scene = m_sceneManager->getCurrentScene();
  const auto className = m_scenePreview.className();

  ScenePreviewControl::Facts facts;
  facts.stopped = m_sceneStatus == SceneStatus::stopped;
  facts.editable = m_joined && m_serverEditable;

  if (scene)
  {
    facts.currentScene = scene->getUUID();
    facts.previewable = replication::sceneScriptIndex(*scene, className).has_value() &&
                        hasScenePreview(*m_assetRegistry, className);
  }

  applyScenePreview(m_scenePreview.update(facts));
}

void EditorApp::handleScenePreview(const net::Message& message)
{
  const auto answer = replication::readScenePreview(message, *m_componentRegistry);

  applyScenePreview(m_scenePreview.handle(answer), answer.changes);
}

void EditorApp::applyScenePreview(const ScenePreviewControl::Outcome& outcome,
                                  const std::vector<ScenePreviewChange>& changes)
{
  if (outcome.overlay == ScenePreviewControl::Overlay::replace)
  {
    m_renderSystem->scenePreview().replace(changes);
  }
  else if (outcome.overlay == ScenePreviewControl::Overlay::clear)
  {
    m_renderSystem->scenePreview().clear();
  }

  if (outcome.request && m_joined && m_serverEditable)
  {
    m_netClient->send(replication::buildPreviewSceneScript(*outcome.request));
  }
}

void EditorApp::resetScenePreview()
{
  m_scenePreview.reset();
  m_renderSystem->scenePreview().clear();
}

void EditorApp::drawScenePreviewBox(const vke::ViewRect& rect)
{
  if (!m_scenePreview.active())
  {
    return;
  }

  // The scene view zeroes the window padding while it draws, so the box sets its own.
  const ImVec2 padding(8.0f, 6.0f);
  const float buttonWidth = ImGui::CalcTextSize("Stop").x + 2.0f * ImGui::GetStyle().FramePadding.x;
  const auto boxWidthFor = [&](const std::string& label) {
    return ImGui::CalcTextSize(label.c_str()).x + ImGui::GetStyle().ItemSpacing.x + buttonWidth + 2.0f * padding.x;
  };
  const std::string text = scenePreviewBox::text(m_scenePreview.className(), m_scenePreview.failed(), rect.width,
                                                 boxWidthFor);
  const ImVec2 size(boxWidthFor(text), ImGui::GetFrameHeight() + 2.0f * padding.y);
  const float top = scenePreviewBox::top(rect.x, rect.y, size.x, m_statsReadoutBox);

  if (!scenePreviewBox::fits(rect.width, size.x) || top + size.y > rect.y + rect.height)
  {
    return;
  }

  ImGui::SetCursorScreenPos(ImVec2(rect.x + scenePreviewBox::margin, top));

  ImGui::PushStyleColor(ImGuiCol_ChildBg, IM_COL32(0, 0, 0, 140));
  ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 4.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, padding);

  bool childFocused = false;

  if (ImGui::BeginChild("##scenePreview", size,
                        ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding,
                        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse))
  {
    childFocused = ImGui::IsWindowFocused();

    drawScenePreviewBoxContents(text);
  }

  ImGui::EndChild();

  // A click inside the child focuses it, and the scene view reads focus from its own window without children.
  if (childFocused)
  {
    ImGui::SetWindowFocus();
  }

  ImGui::PopStyleVar(2);
  ImGui::PopStyleColor();
}

void EditorApp::drawScenePreviewBoxContents(const std::string& text)
{
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted(text.c_str());
  ImGui::SameLine();

  if (ImGui::Button("Stop"))
  {
    applyScenePreview(m_scenePreview.turnOff());
  }
}
