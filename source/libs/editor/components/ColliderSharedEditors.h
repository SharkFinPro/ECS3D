#ifndef COLLIDERSHAREDEDITORS_H
#define COLLIDERSHAREDEDITORS_H

#include <memory>

class AssetRegistry;
class Collider;
class GpuAssetCache;
class MixedFields;

// The inspector rows that more than one collider shape has. Each returns whether it was edited this frame.

// The layer and the mask of layers it collides with.
bool colliderLayerMaskEditor(const std::shared_ptr<Collider>& collider, const MixedFields& mixed);

// What the material slot needs to name the assigned asset.
struct SlotSources {
  std::shared_ptr<GpuAssetCache> cache;
  const AssetRegistry* registry = nullptr;
};

// The material slot, then the bounciness a material replaces. Not for the terrain, whose materials come from its
// palette.
bool colliderSurfaceEditor(const std::shared_ptr<Collider>& collider, const SlotSources& sources,
                           const MixedFields& mixed);

// The "Render Collider" checkbox.
bool colliderRenderGizmoEditor(const std::shared_ptr<Collider>& collider, const MixedFields& mixed);

// The offset position, rotation and scale of a collider shaped by a model: a convex or a static mesh.
template <typename Shape>
bool meshOffsetEditor(Shape& collider, const char* idLabel, const MixedFields& mixed);

#endif //COLLIDERSHAREDEDITORS_H
