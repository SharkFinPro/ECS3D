#ifndef PREVIEWVIEW_H
#define PREVIEWVIEW_H

#include <OrbitCamera.h>
#include <VulkanEngine/components/renderingManager/View.h>
#include <VulkanEngine/components/renderingManager/ViewMask.h>
#include <memory>

namespace vke {
  class DirectionalLight;
  class LightingManager;
  class RenderingManager;
}

// A second view of the renderer that shows one thing alone: the view, the camera circling it and the light that is its
// only one. open() and close() may only run between frames, never from a view's overlay.
class PreviewView {
public:
  PreviewView() = default;
  ~PreviewView();

  PreviewView(const PreviewView&) = delete;
  PreviewView& operator=(const PreviewView&) = delete;

  // Creates the view unless it is open. False, with one warning naming it, when that fails.
  [[nodiscard]] bool open(const std::shared_ptr<vke::RenderingManager>& rendering, const vke::ViewConfig& config,
                          vke::ViewOverlayCallback overlay = {});

  void close();

  // Drops the overlay, for an owner going away before the renderer.
  void clearOverlay();

  [[nodiscard]] bool isOpen() const { return m_view != nullptr; }

  [[nodiscard]] bool isHovered() const { return m_view && m_view->isHovered(); }

  [[nodiscard]] const std::shared_ptr<vke::View>& view() const { return m_view; }

  // The mask naming the view alone; none while it is closed.
  [[nodiscard]] vke::ViewMask mask() const;

  [[nodiscard]] OrbitCamera& camera() { return m_camera; }

  void applyCamera() const;

  // Submits the preview's own light to this view alone, from beside the camera. Each frame the view is used.
  void submitLight(vke::LightingManager& lighting);

  // Orbit and zoom for a view in its own window, called from its overlay.
  void handleWindowInput(const vke::ViewRect& rect);

  // Orbit and zoom for a view placed with View::drawImage, called right after it: the image is the last item.
  void handleImageInput();

private:
  std::shared_ptr<vke::RenderingManager> m_rendering;
  std::shared_ptr<vke::View> m_view;
  std::shared_ptr<vke::DirectionalLight> m_light;
  OrbitCamera m_camera;
  bool m_orbiting = false;
};

#endif //PREVIEWVIEW_H
