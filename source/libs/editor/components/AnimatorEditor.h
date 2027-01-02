#ifndef ANIMATOREDITOR_H
#define ANIMATOREDITOR_H

#include <memory>

class AnimatorPreview;
class ComponentEditor;
class GpuAssetCache;
class AssetRegistry;

// The registry gives the clip slot its clip's name and the clips offered; without it none can be assigned. The cache
// is unused by this non-texture slot and is accepted to match the other asset-slot handlers. Without a preview there
// are no preview controls.
void registerAnimatorEditor(ComponentEditor& componentEditor,
                            std::shared_ptr<GpuAssetCache> assetCache = nullptr,
                            const AssetRegistry* assetRegistry = nullptr,
                            AnimatorPreview* preview = nullptr);

#endif //ANIMATOREDITOR_H
