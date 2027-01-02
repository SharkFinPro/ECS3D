#ifndef MESHCUTFIXTURES_H
#define MESHCUTFIXTURES_H

#include "MeshFixtures.h"

namespace meshCutFixtures {
  using meshFixtures::Geometry;

  inline constexpr float half = 4.0f;

  [[nodiscard]] inline Geometry floorCut(const int across, const int over, const float jitter = 0.0f)
  {
    Geometry g;
    g.sheet({ -half, 0, -half }, { 0, 0, 2 * half }, { 2 * half, 0, 0 }, across, over, jitter);

    return g;
  }
}

#endif //MESHCUTFIXTURES_H
