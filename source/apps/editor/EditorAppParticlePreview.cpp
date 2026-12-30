#include "EditorApp.h"
#include <EditorTheme.h>
#include <Log.h>
#include <ParticlePreviewControls.h>
#include <RenderSystem.h>
#include <Selection.h>
#include <VulkanEngine/VulkanEngine.h>
#include <VulkanEngine/components/renderingManager/RenderingManager.h>
#include <VulkanEngine/components/renderingManager/View.h>
#include <VulkanEngine/components/renderingManager/ViewMask.h>
#include <assets/AssetRegistry.h>
#include <imgui.h>
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <objects/components/Component.h>
#include <objects/components/ParticleEmitter.h>
#include <scenes/SceneManager.h>
#include <cfloat>
#include <exception>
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

void EditorApp::drawParticlePreviewControls(ParticlePreviewControls& controls,
                                            const std::optional<ParticlePreviewStatus>& status)
{
  if (ImGui::Button(controls.paused() ? "Play" : "Pause"))
  {
    controls.togglePaused();
  }

  ImGui::SameLine();

  if (ImGui::Button("Restart"))
  {
    controls.requestRestart();
  }

  float speed = controls.speed();
  ImGui::SetNextItemWidth(-FLT_MIN);

  if (ImGui::SliderFloat("##particlePreviewSpeed", &speed, ParticlePreviewControls::minSpeed,
                         ParticlePreviewControls::maxSpeed, "%.2fx", ImGuiSliderFlags_Logarithmic))
  {
    controls.setSpeed(speed);
  }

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

  drawParticlePreviewBox("##particlePreview", rect, m_particlePreview, m_renderSystem->particlePreviewStatus(*target));
}

void EditorApp::drawParticlePreviewBox(const char* const id, const vke::ViewRect& rect,
                                       ParticlePreviewControls& controls,
                                       const std::optional<ParticlePreviewStatus>& status)
{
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

  if (ImGui::BeginChild(id, ImVec2(width, height),
                        ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding,
                        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse))
  {
    childFocused = ImGui::IsWindowFocused();

    drawParticlePreviewControls(controls, status);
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

void EditorApp::syncParticlePreviewView()
{
  const auto rendering = m_renderer->getRenderingManager();

  if (m_particlePreviewPanelOpen && !m_particlePreviewView)
  {
    std::shared_ptr<vke::View> created;

    try
    {
      created = rendering->createView({
        .name = "Particle Preview",
        .presentation = vke::ViewPresentation::imGuiWindow,
        .camera = nullptr,
        .draws2D = false,
        .directionalShadows = false
      });
      created->setOverlay(
        [this](ImDrawList*, const vke::ViewRect& rect) { drawParticlePreviewPanelOverlay(rect); });
      m_particlePreviewView = created;
    }
    catch (const std::exception& e)
    {
      Log::warn(LogCategory::editor, std::string("Could not open the Particle Preview: ") + e.what());
      m_particlePreviewPanelOpen = false;

      if (created)
      {
        rendering->destroyView(created);
      }

      m_particlePreviewView.reset();
    }
  }
  else if (!m_particlePreviewPanelOpen && m_particlePreviewView)
  {
    m_particlePreviewView->setOverlay({});
    rendering->destroyView(m_particlePreviewView);
    m_particlePreviewView.reset();
    m_particlePreviewOrbiting = false;
  }

  m_renderSystem->setSceneViewMask(m_particlePreviewView
    ? vke::ViewMask::all().without(m_particlePreviewView->getViewMask())
    : vke::ViewMask::all());
}

std::optional<uuids::uuid> EditorApp::particlePreviewEffect(const ObjectManager* objectManager) const
{
  const auto asset = m_selection->assetUUID();
  const bool isEffect = asset && m_assetRegistry->particleEffect(*asset);
  std::optional<uuids::uuid> emitterEffect;

  if (const auto selected = m_selection->objectUUID(); selected && objectManager)
  {
    const auto object = objectManager->getObjectByUUID(*selected);
    const auto emitter = object ? object->getComponent<ParticleEmitter>(ComponentType::particleEmitter) : nullptr;

    if (emitter)
    {
      emitterEffect = emitter->getEffect();
    }
  }

  return particlePanelEffect(asset, isEffect, emitterEffect);
}

void EditorApp::drawParticlePreviewPanel(const ObjectManager* objectManager)
{
  if (!m_particlePreviewView)
  {
    m_particlePanelControls.retarget(std::nullopt);
    m_renderSystem->drawIsolatedParticleEffect(*m_assetCache, std::nullopt, {}, vke::ViewMask::none());
    return;
  }

  const auto effect = particlePreviewEffect(objectManager);
  m_particlePanelControls.retarget(effect);

  m_particlePreviewView->setCameraParameters(m_particlePreviewCamera.position(), m_particlePreviewCamera.viewMatrix());
  m_renderSystem->drawIsolatedParticleEffect(*m_assetCache, effect, m_particlePanelControls.takeOverride(),
                                             m_particlePreviewView->getViewMask());
}

void EditorApp::handleParticlePreviewOrbitInput(const vke::ViewRect& rect)
{
  const ImGuiIO& io = ImGui::GetIO();

  // The view is not hovered over the controls box, a child window, so a press there never starts an orbit; the
  // rectangle test keeps a press on the window's title bar or border from starting one.
  const bool hovered = m_particlePreviewView->isHovered() && io.MousePos.x >= rect.x &&
                       io.MousePos.x < rect.x + rect.width && io.MousePos.y >= rect.y &&
                       io.MousePos.y < rect.y + rect.height;

  if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
  {
    m_particlePreviewOrbiting = true;
  }

  if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
  {
    m_particlePreviewOrbiting = false;
  }

  if (m_particlePreviewOrbiting)
  {
    m_particlePreviewCamera.orbit(io.MouseDelta.x, io.MouseDelta.y);
  }

  if (hovered)
  {
    m_particlePreviewCamera.zoom(io.MouseWheel);
  }
}

void EditorApp::drawParticlePreviewPanelOverlay(const vke::ViewRect& rect)
{
  if (!m_particlePreviewView)
  {
    return;
  }

  handleParticlePreviewOrbitInput(rect);

  if (!m_particlePanelControls.target())
  {
    constexpr const char* hint = "Select a particle effect asset";
    const ImVec2 size = ImGui::CalcTextSize(hint);

    ImGui::SetCursorScreenPos(ImVec2(rect.x + (rect.width - size.x) * 0.5f, rect.y + (rect.height - size.y) * 0.5f));
    ImGui::TextColored(theme::t2, "%s", hint);
    return;
  }

  drawParticlePreviewBox("##particlePanel", rect, m_particlePanelControls, m_renderSystem->isolatedParticleStatus());
}
