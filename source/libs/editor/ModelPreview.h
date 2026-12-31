#ifndef MODELPREVIEW_H
#define MODELPREVIEW_H

#include "PreviewRenderGate.h"
#include "PreviewView.h"
#include <uuid.h>
#include <cstdint>
#include <memory>
#include <optional>

namespace vke {
  class DirectionalLight;
  class RenderObject;
}

class GpuAssetCache;

// The Inspector's live view of the selected model, alone under its own light. The view exists from the first time it is
// drawn until no model is selected, and renders only when what it shows changes.
class ModelPreview {
public:
  explicit ModelPreview(std::shared_ptr<GpuAssetCache> assetCache);

  // Called while the GUI is built: places the view at the cursor at this size and takes its input. False, having drawn
  // nothing, when the model cannot be shown.
  [[nodiscard]] bool show(const uuids::uuid& model, float width, float height);

  // Once a frame before anything is submitted: closes the view unless the model it was made for is still selected.
  void sync(const std::optional<uuids::uuid>& selectedModel);

  // Once a frame before render(), after the asset cache has applied a reset: submits what show() placed.
  void submit();

  [[nodiscard]] PreviewView& preview() { return m_preview; }

private:
  void frameModel(const uuids::uuid& model);

  void buildObject();

  void releaseObject();

  // Submits the preview's own light to its view alone, from beside the camera.
  void submitLight();

  void requestFrames();

  std::shared_ptr<GpuAssetCache> m_assetCache;
  PreviewView m_preview;
  PreviewRenderGate m_gate;
  std::shared_ptr<vke::RenderObject> m_object;
  std::shared_ptr<vke::DirectionalLight> m_light;
  std::uint64_t m_objectResetCount = 0;
  // The model the camera was framed for, kept while the view is closed so that it is looked at as it was left.
  uuids::uuid m_model;
  float m_width = 0.0f;
  float m_height = 0.0f;
  bool m_shown = false;
  // The model whose view could not be created, so it is not tried (and warned about) every frame.
  std::optional<uuids::uuid> m_failedModel;
};

#endif //MODELPREVIEW_H
