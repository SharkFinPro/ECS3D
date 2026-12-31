#ifndef STATICMESHCOLLIDEREDITOR_H
#define STATICMESHCOLLIDEREDITOR_H

#include <memory>

class AssetRegistry;
class ComponentEditor;
class GpuAssetCache;

void registerStaticMeshColliderEditor(ComponentEditor& componentEditor, std::shared_ptr<GpuAssetCache> assetCache,
                                      const AssetRegistry* assetRegistry);

#endif //STATICMESHCOLLIDEREDITOR_H
