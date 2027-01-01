#ifndef ACCENTSLIDERLAYOUT_H
#define ACCENTSLIDERLAYOUT_H

#include <algorithm>
#include <cmath>

// Horizontal geometry of an inspector slider row: the track runs from `trackStart` to `trackEnd`, then a gap
// holds the thumb's glow ring, then the value column ends at `valueRight`.
struct SliderLayout
{
  float trackStart = 0.0f;
  float trackEnd = 0.0f;
  float valueRight = 0.0f;

  [[nodiscard]] float trackLength() const
  {
    return trackEnd - trackStart;
  }
};

// Gap between the track end and the value column. The thumb's glow ring has radius 9 and is centered on
// trackEnd at the maximum, so the gap clears it with room to spare.
inline constexpr float sliderValueGap = 14.0f;

// Least clearance between a label and the track: the thumb reaches its radius of 9 left of the track start.
inline constexpr float sliderLabelGap = 12.0f;

// A track shorter than this is too short to drag, so the label takes a line of its own.
inline constexpr float sliderMinimumTrack = 48.0f;

// A row narrower than the value column and gap gets a zero-length track rather than a negative one.
[[nodiscard]] inline SliderLayout sliderLayout(const float rowX, const float rowWidth, const float valueColumnWidth,
                                               const float gap = sliderValueGap)
{
  SliderLayout layout;
  layout.trackStart = rowX;
  layout.valueRight = rowX + std::max(0.0f, rowWidth);
  layout.trackEnd = std::max(layout.trackStart, layout.valueRight - valueColumnWidth - gap);
  return layout;
}

// How a slider row shares its width with its label.
struct SliderRowPlan
{
  bool labelOnOwnLine = false;
  float trackOffset = 0.0f;
};

// `labelColumn` is where a row label puts its control, and `trackOffset` where the track starts, both measured
// from the left edge of the row.
[[nodiscard]] inline SliderRowPlan sliderRowPlan(const float rowWidth, const float labelWidth, const float labelColumn,
                                                 const float valueColumnWidth)
{
  const float offset = std::max(labelColumn, labelWidth + sliderLabelGap);
  if (sliderLayout(0.0f, rowWidth - offset, valueColumnWidth).trackLength() < sliderMinimumTrack)
  {
    return { true, 0.0f };
  }

  return { false, offset };
}

// Logarithmic gives the low end of the track most of its length, so small values can be set. It keeps both ends,
// a zero minimum included.
enum class SliderScale { linear, logarithmic };

inline constexpr float sliderLogBase = 1000.0f;

// Where `value` sits along the track, from 0 to 1.
[[nodiscard]] inline float sliderFraction(const float value, const float min, const float max,
                                          const SliderScale scale = SliderScale::linear)
{
  const float fraction = std::clamp((value - min) / (max - min), 0.0f, 1.0f);
  if (scale == SliderScale::linear)
  {
    return fraction;
  }

  return std::log1p(fraction * (sliderLogBase - 1.0f)) / std::log(sliderLogBase);
}

// Maps a mouse x to a value in [min, max]. Positions beyond either end of the track clamp, so dragging over
// the number keeps the maximum. A zero-length track yields min.
[[nodiscard]] inline float sliderValueAt(const float mouseX, const SliderLayout& layout, const float min,
                                         const float max, const SliderScale scale = SliderScale::linear)
{
  const float length = layout.trackLength();
  if (length <= 0.0f)
  {
    return min;
  }

  const float t = std::clamp((mouseX - layout.trackStart) / length, 0.0f, 1.0f);
  const float fraction = scale == SliderScale::linear
    ? t
    : std::expm1(t * std::log(sliderLogBase)) / (sliderLogBase - 1.0f);
  return min + (max - min) * fraction;
}

#endif
