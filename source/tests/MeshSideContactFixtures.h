#ifndef MESHSIDECONTACTFIXTURES_H
#define MESHSIDECONTACTFIXTURES_H

#include "MeshWorld.h"

namespace meshSideContactFixtures {
  using meshWorld::Geometry;

  // A floor up to x = 0, and a step of the height from there on.
  inline Geometry step(const float height)
  {
    Geometry geometry;
    geometry.floor(-80, 0, -40, 40);
    geometry.solid({ 0, -1, -40 }, { 600, height, 40 });

    return geometry;
  }
}

#endif //MESHSIDECONTACTFIXTURES_H
