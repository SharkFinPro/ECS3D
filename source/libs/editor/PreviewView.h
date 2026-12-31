#ifndef PREVIEWVIEW_H
#define PREVIEWVIEW_H

#include <OrbitCamera.h>
#include <VulkanEngine/components/renderingManager/View.h>
#include <VulkanEngine/components/renderingManager/ViewMask.h>
#include <memory>

namespace vke {
  class RenderingManager;
}

// A second view of the renderer that shows one thing alone: the view and the camera circling it. open() and close()
// may only run between frames, never from a view's overlay.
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

  // Orbit and zoom for a view in its own window, called from its overlay.
  void handleWindowInput(const vke::ViewRect& rect);

  // Orbit and zoom for a view placed with View::drawImage, called right after it: the image is the last item.
  void handleImageInput();

private:
  std::shared_ptr<vke::RenderingManager> m_rendering;
  std::shared_ptr<vke::View> m_view;
  OrbitCamera m_camera;
  bool m_orbiting = false;
};

#endif //PREVIEWVIEW_H
