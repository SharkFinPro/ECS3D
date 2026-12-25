#ifndef AUDIOSOURCEEDITOR_H
#define AUDIOSOURCEEDITOR_H

#include <memory>

class ComponentEditor;
class GpuAssetCache;
class AssetRegistry;

// The registry gives the clip slot the assigned sound's name; without it the slot shows "None". The cache is
// unused by this non-texture slot and is accepted to match the other asset-slot handlers.
void registerAudioSourceEditor(ComponentEditor& componentEditor,
                               std::shared_ptr<GpuAssetCache> assetCache = nullptr,
                               const AssetRegistry* assetRegistry = nullptr);

#endif //AUDIOSOURCEEDITOR_H
