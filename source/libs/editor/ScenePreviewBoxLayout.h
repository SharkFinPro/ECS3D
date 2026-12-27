#ifndef SCENEPREVIEWBOXLAYOUT_H
#define SCENEPREVIEWBOXLAYOUT_H

#include <optional>

// Where the Scene View's preview box goes: the top left corner, moved below the stats readout in the top right when a
// narrow view would make them overlap.
namespace scenePreviewBox {
  inline constexpr float margin = 8.0f;

  struct StatsReadout {
    float left;
    float bottom;
  };

  [[nodiscard]] inline float top(const float viewLeft, const float viewTop, const float boxWidth,
                                 const std::optional<StatsReadout>& stats)
  {
    const bool overlaps = stats && viewLeft + margin + boxWidth + margin > stats->left;

    return overlaps ? stats->bottom + margin : viewTop + margin;
  }
}

#endif //SCENEPREVIEWBOXLAYOUT_H
