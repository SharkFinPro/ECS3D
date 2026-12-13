#ifndef PARTICLEEMITTEREDITOR_H
#define PARTICLEEMITTEREDITOR_H

#include <memory>

class ComponentEditor;
class GpuAssetCache;
class AssetRegistry;

// The registry gives the effect slot the assigned effect's name; without it the slot shows "None". The cache is
// unused by this non-texture slot and is accepted to match the other asset-slot handlers.
void registerParticleEmitterEditor(ComponentEditor& componentEditor,
                                   std::shared_ptr<GpuAssetCache> assetCache = nullptr,
                                   const AssetRegistry* assetRegistry = nullptr);

#endif //PARTICLEEMITTEREDITOR_H
