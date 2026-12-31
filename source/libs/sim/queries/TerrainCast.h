#ifndef TERRAINCAST_H
#define TERRAINCAST_H

#include "ShapeCast.h"
#include <glm/vec3.hpp>
#include <memory>
#include <optional>

class Collider;
class Transform;

namespace queryDetail {
  // castShape for a terrain collider the probe does not overlap where it starts.
  [[nodiscard]] std::optional<ShapeContact> castAtTerrain(ShapeProbe& probe, const std::shared_ptr<Collider>& collider,
                                                          const Transform& transform, const glm::vec3& dir,
                                                          float maxDistance);
}

#endif //TERRAINCAST_H
