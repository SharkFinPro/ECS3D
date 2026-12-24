#ifndef PARTICLEEFFECTINSPECTOR_H
#define PARTICLEEFFECTINSPECTOR_H

#include "ParticleCurveEditor.h"
#include "ParticleEffectEdits.h"
#include "ParticleGradientEditor.h"
#include <uuid.h>
#include <cstddef>
#include <memory>

struct AssetRecord;
class AssetRegistry;
class GpuAssetCache;

// The Inspector's body for a particle effect asset: the layer list and the selected layer's settings. It only
// draws; ParticleEffectEdits decides when an edit previews and when it commits.
class ParticleEffectInspector {
public:
  explicit ParticleEffectInspector(std::shared_ptr<GpuAssetCache> assetCache);

  void setPreviewCallback(ParticleEffectEdits::PreviewCallback callback);

  void setCommitCallback(ParticleEffectEdits::CommitCallback callback);

  void setAssetRegistry(const AssetRegistry* registry);

  // When false (read-only server), every control is disabled.
  void setEditable(bool editable);

  void display(const AssetRecord& record);

  // Commits an edit still pending, for the frames that do not draw an effect.
  void settle();

  // True while an edit is previewed in the registry but not committed.
  [[nodiscard]] bool hasPendingEdit() const;

private:
  std::shared_ptr<GpuAssetCache> m_assetCache;
  const AssetRegistry* m_assetRegistry = nullptr;
  bool m_editable = true;
  ParticleEffectEdits m_edits;
  ParticleGradientEditor m_colorGradient;
  ParticleCurveEditor m_sizeCurve;
  ParticleCurveEditor m_speedCurve;
  // The keys the over-life editors last showed; any other set (or a rebuilt body) clears their selected key.
  uuids::uuid m_overLifeAsset;
  size_t m_overLifeLayer = 0;
  size_t m_overLifeLayerCount = 0;

  // The layer name being typed, and the layer it was started on; applied when the field loses focus.
  char m_nameBuffer[ParticleLayer::maxNameLength + 1] = {};
  bool m_nameFieldActive = false;
  size_t m_nameLayer = 0;

  void displayLayerList();

  [[nodiscard]] bool displayLayer(ParticleLayer& layer);
  [[nodiscard]] bool displayEmission(ParticleLayer& layer);
  [[nodiscard]] bool displayShape(ParticleLayer& layer);
  [[nodiscard]] bool displayParticles(ParticleLayer& layer);
  [[nodiscard]] bool displayOverLife(ParticleLayer& layer);
  [[nodiscard]] bool displayForces(ParticleLayer& layer);
  [[nodiscard]] bool displayRendering(ParticleLayer& layer);
};

#endif //PARTICLEEFFECTINSPECTOR_H
