#ifndef SCENEPREVIEWBOXLAYOUT_H
#define SCENEPREVIEWBOXLAYOUT_H

#include <functional>
#include <optional>
#include <string>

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

  [[nodiscard]] inline bool fits(const float viewWidth, const float boxWidth)
  {
    return viewWidth >= boxWidth + 2.0f * margin;
  }

  // A failure's full sentence is wide, so a view without room for it keeps the box and its Stop button with less.
  [[nodiscard]] inline std::string text(const std::string& className, const bool failed, const float viewWidth,
                                        const std::function<float(const std::string&)>& boxWidthFor)
  {
    if (!failed)
    {
      return "Previewing " + className;
    }

    const std::string full = "Preview of " + className + " failed; the Console says why";

    return fits(viewWidth, boxWidthFor(full)) ? full : "Preview failed";
  }
}

#endif //SCENEPREVIEWBOXLAYOUT_H
