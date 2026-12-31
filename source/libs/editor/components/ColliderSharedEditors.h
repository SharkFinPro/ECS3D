#ifndef COLLIDERSHAREDEDITORS_H
#define COLLIDERSHAREDEDITORS_H

#include <memory>

class Collider;
class MixedFields;

// The inspector rows that more than one collider shape has. Each returns whether it was edited this frame.

// The layer and the mask of layers it collides with.
bool colliderLayerMaskEditor(const std::shared_ptr<Collider>& collider, const MixedFields& mixed);

// Not for the terrain, which has no bounciness.
bool colliderBouncinessEditor(const std::shared_ptr<Collider>& collider, const MixedFields& mixed);

// The "Render Collider" checkbox.
bool colliderRenderGizmoEditor(const std::shared_ptr<Collider>& collider, const MixedFields& mixed);

// The offset position, rotation and scale of a collider shaped by a model: a convex or a static mesh.
template <typename Shape>
bool meshOffsetEditor(Shape& collider, const char* idLabel, const MixedFields& mixed);

#endif //COLLIDERSHAREDEDITORS_H
