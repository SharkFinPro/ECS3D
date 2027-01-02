#ifndef MESHPHYSICSFIXTURES_H
#define MESHPHYSICSFIXTURES_H

#include "MeshWorld.h"

namespace meshPhysicsFixtures {
  using namespace meshWorld;

  inline constexpr int ticksPerSecond = 50;

  inline float restingHeight(const Shape shape)
  {
    return shape == Shape::capsule ? 1.0f : 0.5f;
  }

  // A wall in the x = 0 plane facing -x, one triangle thick.
  inline Geometry wall()
  {
    Geometry geometry;
    geometry.quad({ 0, -20, -20 }, { 0, -20, 20 }, { 0, 20, 20 }, { 0, 20, -20 });

    return geometry;
  }
}

#endif //MESHPHYSICSFIXTURES_H
