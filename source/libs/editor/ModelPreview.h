#ifndef MODELPREVIEW_H
#define MODELPREVIEW_H

#include "PreviewRenderGate.h"
#include "PreviewView.h"
#include <AnimationPose.h>
#include <uuid.h>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>

namespace vke {
  class DirectionalLight;
  class RenderObject;
  class RiggedObject;
}

class GpuAssetCache;
enum class AssetType;

// The Inspector's live view of the selected model, or of a clip on its rig, alone under its own light. The view exists
// from the first time it is drawn until no model is selected, and renders only when what it shows changes.
class ModelPreview {
public:
  explicit ModelPreview(std::shared_ptr<GpuAssetCache> assetCache);

  // Called while the GUI is built: places the view at the cursor at this size and takes its input. False, having drawn
  // nothing, when the model cannot be shown. With a clip it shows the model's rig in it.
  [[nodiscard]] bool show(const uuids::uuid& model, float width, float height,
                          const std::optional<ClipPreview>& clip = std::nullopt);

  // Once a frame before anything is submitted: closes the view unless the model it was made for is still selected.
  void sync(const std::optional<uuids::uuid>& selectedModel);

  // Once a frame before render(), after the asset cache has applied a reset: submits what show() placed.
  void submit();

  [[nodiscard]] PreviewView& preview() { return m_preview; }

private:
  // What the renderer's level of detail decides from, of all the meshes shown.
  struct MeshState {
    const void* mesh = nullptr;
    std::uint32_t lodCount = 0;
    std::uint32_t finestResidentLevel = 0;
    bool streaming = false;
  };

  // What a rig was tried to be made from, so a failure is not tried again until one of these changes.
  struct RigAttempt {
    uuids::uuid model;
    std::size_t registryVersion = 0;
    std::uint64_t resetCount = 0;

    bool operator==(const RigAttempt&) const = default;
  };

  void frameModel(const uuids::uuid& model);

  // Creates the view unless it is open. False when that fails.
  [[nodiscard]] bool openView();

  // Makes what m_clip asks for, the rig or the plain object. False when there is none.
  [[nodiscard]] bool prepareObject();

  [[nodiscard]] bool prepareRig();

  void buildObject();

  void buildRig();

  // Releases a rig from before a reset, or of a model whose skeleton is another now or gone.
  void dropOutdatedRig();

  void releaseObject();

  void releaseModelObject();

  void releaseRig();

  void submitObject();

  [[nodiscard]] MeshState meshState() const;

  // Submits the preview's own light to its view alone, from beside the camera.
  void submitLight();

  void requestFrames();

  std::shared_ptr<GpuAssetCache> m_assetCache;
  PreviewView m_preview;
  PreviewRenderGate m_gate;
  std::shared_ptr<vke::RenderObject> m_object;
  std::shared_ptr<vke::DirectionalLight> m_light;
  std::shared_ptr<vke::RiggedObject> m_rig;
  std::optional<RigPlayback> m_playback;
  std::optional<ClipPreview> m_clip;
  // The skeleton record m_rig was made with, and the registry version it was last compared at.
  std::shared_ptr<const SkeletonAsset> m_rigSkeleton;
  std::size_t m_rigRegistryVersion = 0;
  std::optional<RigAttempt> m_failedRig;
  std::uint64_t m_objectResetCount = 0;
  // The model the camera was framed for, kept while the view is closed so that it is looked at as it was left.
  uuids::uuid m_model;
  float m_width = 0.0f;
  float m_height = 0.0f;
  bool m_shown = false;
  // The model whose view could not be created, so it is not tried (and warned about) every frame.
  std::optional<uuids::uuid> m_failedModel;
};

// The live view with its hint at the cursor, or the type's icon where there is none. preview may be null. True when
// the live view was drawn.
bool drawModelViewBox(ModelPreview* preview, const GpuAssetCache& assetCache, const uuids::uuid& model,
                      AssetType type, const std::optional<ClipPreview>& clip = std::nullopt);

#endif //MODELPREVIEW_H
