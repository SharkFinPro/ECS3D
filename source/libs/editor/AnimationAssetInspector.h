#ifndef ANIMATIONASSETINSPECTOR_H
#define ANIMATIONASSETINSPECTOR_H

#include "AnimationAssetDetails.h"
#include "ClipPreviewClock.h"
#include <uuid.h>
#include <memory>
#include <optional>
#include <string>

class GpuAssetCache;
class ModelPreview;
struct AssetRecord;

// The Inspector's body for a skeleton or an animation clip. It only reads, so it works on a read-only server and
// while the scene runs.
class AnimationAssetInspector {
public:
  explicit AnimationAssetInspector(std::shared_ptr<GpuAssetCache> assetCache);

  void setAssetRegistry(const AssetRegistry* registry);

  // Draws the clips; without one no clip can be previewed.
  void setModelPreview(std::shared_ptr<ModelPreview> preview);

  // Once a frame, also while the Inspector is hidden: a clip selected again starts over.
  void setSelectedAsset(const std::optional<uuids::uuid>& asset);

  // shown is false while the Inspector window is hidden.
  void display(const AssetRecord& record, bool shown);

private:
  void displaySkeleton(const uuids::uuid& uuid) const;

  void displayBoneTree(const uuids::uuid& uuid, const Skeleton& skeleton) const;

  void displayClip(const uuids::uuid& uuid, bool shown);

  void displayClipView(const uuids::uuid& uuid, float duration, const uuids::uuid& model, bool shown);

  void displayClipControls();

  void displayClipDetails(const AnimationClipAsset& clip) const;

  // The asset's display name, or "-" when it is not registered.
  [[nodiscard]] std::string assetName(const uuids::uuid& uuid) const;

  std::shared_ptr<GpuAssetCache> m_assetCache;
  std::shared_ptr<ModelPreview> m_modelPreview;
  const AssetRegistry* m_assetRegistry = nullptr;

  animationAssetDetails::PreviewedModel m_previewedModel;
  SelectedClipClock m_clipClock;
};

#endif //ANIMATIONASSETINSPECTOR_H
