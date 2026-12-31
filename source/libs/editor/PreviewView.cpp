#include "PreviewView.h"
#include <Log.h>
#include <ModelFraming.h>
#include <VulkanEngine/components/lighting/LightingManager.h>
#include <VulkanEngine/components/lighting/lights/DirectionalLight.h>
#include <VulkanEngine/components/renderingManager/RenderingManager.h>
#include <imgui.h>
#include <exception>
#include <string>
#include <utility>

PreviewView::~PreviewView()
{
  clearOverlay();
}

bool PreviewView::open(const std::shared_ptr<vke::RenderingManager>& rendering, const vke::ViewConfig& config,
                       vke::ViewOverlayCallback overlay)
{
  if (m_view)
  {
    return true;
  }

  m_rendering = rendering;

  try
  {
    m_view = rendering->createView(config);
    m_view->setOverlay(std::move(overlay));
  }
  catch (const std::exception& e)
  {
    Log::warn(LogCategory::editor, "Could not open the " + config.name + ": " + e.what());
    close();
    return false;
  }

  return true;
}

void PreviewView::close()
{
  if (!m_view)
  {
    return;
  }

  m_view->setOverlay({});
  m_rendering->destroyView(m_view);
  m_view.reset();
  m_orbiting = false;
}

void PreviewView::clearOverlay()
{
  if (m_view)
  {
    m_view->setOverlay({});
  }
}

vke::ViewMask PreviewView::mask() const
{
  return m_view ? m_view->getViewMask() : vke::ViewMask::none();
}

void PreviewView::applyCamera() const
{
  if (m_view)
  {
    m_view->setCameraParameters(m_camera.position(), m_camera.viewMatrix());
  }
}

void PreviewView::submitLight(vke::LightingManager& lighting)
{
  if (!m_view)
  {
    return;
  }

  const glm::vec3 direction = modelFraming::keyLightDirection(m_camera.position(), m_camera.target());

  if (!m_light)
  {
    // Moderate, since a scene's own light never adds to it and white should not clip.
    m_light = std::dynamic_pointer_cast<vke::DirectionalLight>(
      lighting.createDirectionalLight(direction, glm::vec3(1.0f), 0.3f, 0.7f, 0.15f));
    m_light->setCastsShadows(false);
  }

  m_light->setDirection(direction);
  lighting.renderLight(m_light, m_view->getViewMask());
}

void PreviewView::handleWindowInput(const vke::ViewRect& rect)
{
  if (!m_view)
  {
    return;
  }

  const ImGuiIO& io = ImGui::GetIO();

  // The view is not hovered over an overlay's child window, so a press there never starts an orbit; the rectangle test
  // keeps a press on the window's title bar or border from starting one.
  const bool hovered = m_view->isHovered() && io.MousePos.x >= rect.x && io.MousePos.x < rect.x + rect.width &&
                       io.MousePos.y >= rect.y && io.MousePos.y < rect.y + rect.height;

  if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
  {
    m_orbiting = true;
  }

  if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
  {
    m_orbiting = false;
  }

  if (m_orbiting)
  {
    m_camera.orbit(io.MouseDelta.x, io.MouseDelta.y);
  }

  if (hovered)
  {
    m_camera.zoom(io.MouseWheel);
  }
}

void PreviewView::handleImageInput()
{
  const ImGuiIO& io = ImGui::GetIO();

  // Keeps the wheel from also scrolling the window the image is in.
  ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);

  if (ImGui::IsItemActive())
  {
    m_camera.orbit(io.MouseDelta.x, io.MouseDelta.y);
  }

  if (ImGui::IsItemHovered())
  {
    m_camera.zoom(io.MouseWheel);
  }
}
