#ifndef CYLINDERGIZMO_H
#define CYLINDERGIZMO_H

#include <objects/components/collisions/CylinderCollider.h>
#include <glm/vec3.hpp>

// A cylinder outline is one unit cylinder (radius 1, y in [-1, 1]) placed at the collider's world center and
// sized by its world radius and half height. The mesh takes the collider's own world orientation.
struct CylinderGizmoLayout {
  glm::vec3 position;
  glm::vec3 scale;
};

[[nodiscard]] inline CylinderGizmoLayout layoutCylinderGizmo(const CylinderSupport& support)
{
  return {
    .position = support.center,
    .scale = glm::vec3(support.radius, support.halfHeight, support.radius)
  };
}

#endif //CYLINDERGIZMO_H
