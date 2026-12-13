#include "EditorApp.h"
#include <EditorTheme.h>
#include <ParticlePreviewControls.h>
#include <RenderSystem.h>
#include <VulkanEngine/components/renderingManager/View.h>
#include <imgui.h>
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <objects/components/Component.h>
#include <objects/components/ParticleEmitter.h>
#include <scenes/SceneManager.h>
#include <cfloat>
#include <string>

void EditorApp::retargetParticlePreview(const ObjectManager& objectManager)
{
  std::optional<uuids::uuid> target;

  if (const auto selected = m_selection->objectUUID())
  {
    const auto object = objectManager.getObjectByUUID(*selected);

    if (object && object->getComponent<ParticleEmitter>(ComponentType::particleEmitter))
    {
      target = selected;
    }
  }

  m_particlePreview.retarget(target);

  if (m_sceneStatus != m_particlePreviewSeenStatus)
  {
    m_particlePreviewSeenStatus = m_sceneStatus;
    m_particlePreview.reset();
  }
}

void EditorApp::drawParticlePreviewControls(const uuids::uuid& target)
{
  if (ImGui::Button(m_particlePreview.paused() ? "Play" : "Pause"))
  {
    m_particlePreview.togglePaused();
  }

  ImGui::SameLine();

  if (ImGui::Button("Restart"))
  {
    m_particlePreview.requestRestart();
  }

  float speed = m_particlePreview.speed();
  ImGui::SetNextItemWidth(-FLT_MIN);

  if (ImGui::SliderFloat("##particlePreviewSpeed", &speed, ParticlePreviewControls::minSpeed,
                         ParticlePreviewControls::maxSpeed, "%.2fx", ImGuiSliderFlags_Logarithmic))
  {
    m_particlePreview.setSpeed(speed);
  }

  const auto status = m_renderSystem->particlePreviewStatus(target);
  const std::string readout = status ? particlePreviewReadout(status->elapsed, status->alive) : std::string("-");
  ImGui::TextColored(theme::t2, "%s", readout.c_str());
}

void EditorApp::drawParticlePreviewOverlay(const vke::ViewRect& rect)
{
  const auto& target = m_particlePreview.target();

  if (!target || m_viewCameraObject)
  {
    return;
  }

  constexpr float margin = 8.0f;
  constexpr float width = 230.0f;

  // The scene view zeroes the window padding while it draws, so the box sets its own.
  const ImVec2 padding(8.0f, 6.0f);
  const float spacing = ImGui::GetStyle().ItemSpacing.y;
  const float height = 2.0f * ImGui::GetFrameHeight() + ImGui::GetTextLineHeight() + 2.0f * spacing + 2.0f * padding.y;

  if (rect.width < width + 2.0f * margin || rect.height < height + 2.0f * margin)
  {
    return;
  }

  ImGui::SetCursorScreenPos(ImVec2(rect.x + margin, rect.y + rect.height - margin - height));

  ImGui::PushStyleColor(ImGuiCol_ChildBg, IM_COL32(0, 0, 0, 140));
  ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 4.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, padding);

  bool childFocused = false;

  if (ImGui::BeginChild("##particlePreview", ImVec2(width, height),
                        ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding,
                        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse))
  {
    childFocused = ImGui::IsWindowFocused();

    drawParticlePreviewControls(*target);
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
