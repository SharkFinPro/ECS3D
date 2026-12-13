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
}

void EditorApp::drawParticlePreviewOverlay(const vke::ViewRect& rect)
{
  const auto& target = m_particlePreview.target();

  if (!target)
  {
    return;
  }

  constexpr float margin = 8.0f;
  constexpr float width = 230.0f;

  const float padding = ImGui::GetStyle().WindowPadding.x;
  const float spacing = ImGui::GetStyle().ItemSpacing.y;
  const float height = 2.0f * ImGui::GetFrameHeight() + ImGui::GetTextLineHeight() + 2.0f * spacing + 2.0f * padding;

  ImGui::SetCursorScreenPos(ImVec2(rect.x + margin, rect.y + rect.height - margin - height));

  ImGui::PushStyleColor(ImGuiCol_ChildBg, IM_COL32(0, 0, 0, 140));
  ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 4.0f);

  if (ImGui::BeginChild("##particlePreview", ImVec2(width, height), ImGuiChildFlags_Borders,
                        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse))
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

    const auto status = m_renderSystem->particlePreviewStatus(*target);
    const std::string readout = status ? particlePreviewReadout(status->elapsed, status->alive) : std::string("-");
    ImGui::TextColored(theme::t2, "%s", readout.c_str());
  }

  ImGui::EndChild();
  ImGui::PopStyleVar();
  ImGui::PopStyleColor();
}
