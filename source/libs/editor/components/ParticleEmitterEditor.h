#ifndef PARTICLEEMITTEREDITOR_H
#define PARTICLEEMITTEREDITOR_H

#include <memory>

class ComponentEditor;
class GpuAssetCache;
class AssetRegistry;

// The cache and registry let the effect slot show the assigned effect's name. Both may be null, in which case
// the slot shows "None".
void registerParticleEmitterEditor(ComponentEditor& componentEditor,
                                   std::shared_ptr<GpuAssetCache> assetCache = nullptr,
                                   const AssetRegistry* assetRegistry = nullptr);

#endif //PARTICLEEMITTEREDITOR_H
