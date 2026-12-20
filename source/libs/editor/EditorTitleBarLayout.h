#ifndef EDITORTITLEBARLAYOUT_H
#define EDITORTITLEBARLAYOUT_H

#include <algorithm>
#include <cmath>
#include <optional>

// Where the editor's custom title bar puts its parts. Header-only and free of ImGui and the renderer so the
// geometry runs in the headless tests. All boxes are in bar coordinates: the bar's top left is the window's
// content origin.
struct TitleBarBox
{
  float x = 0.0f;
  float y = 0.0f;
  float width = 0.0f;
  float height = 0.0f;

  [[nodiscard]] bool isEmpty() const noexcept
  {
    return width <= 0.0f || height <= 0.0f;
  }

  [[nodiscard]] float right() const noexcept
  {
    return x + width;
  }

  [[nodiscard]] float bottom() const noexcept
  {
    return y + height;
  }
};

namespace editorTitleBar
{
  // Unscaled pixels, matching the launcher's title bar.
  inline constexpr float barHeight = 42.0f;
  inline constexpr float markLeft = 13.0f;
  inline constexpr float markSize = 22.0f;
  inline constexpr float labelGap = 11.0f;
  inline constexpr float buttonWidth = 34.0f;
  inline constexpr float buttonHeight = 28.0f;
  inline constexpr float buttonGap = 2.0f;
  inline constexpr float buttonRightMargin = 6.0f;
  inline constexpr float buttonCornerRadius = 6.0f;
  inline constexpr float menuGap = 16.0f;
}

struct EditorTitleBarInput
{
  float width = 0.0f;
  float scale = 1.0f;

  // Where the window system's own buttons end (the macOS traffic lights); 0 elsewhere.
  float leftInset = 0.0f;

  // False when the window system keeps its own buttons, so the bar draws none.
  bool windowButtons = true;
};

struct EditorTitleBarGeometry
{
  float height = 0.0f;
  TitleBarBox caption;
  TitleBarBox mark;
  float brandLeft = 0.0f;
  TitleBarBox minimize;
  TitleBarBox maximize;
  TitleBarBox close;

  // The left edge of the minimize button, or the bar's width when there are no buttons.
  float buttonsLeft = 0.0f;
};

[[nodiscard]] inline EditorTitleBarGeometry layoutEditorTitleBar(const EditorTitleBarInput& input)
{
  const auto scaled = [&input](const float value)
  {
    return std::round(value * input.scale);
  };

  EditorTitleBarGeometry geometry;
  geometry.height = scaled(editorTitleBar::barHeight);
  geometry.caption = { 0.0f, 0.0f, input.width, geometry.height };

  const float markSize = scaled(editorTitleBar::markSize);
  const float inset = input.leftInset > 0.0f ? input.leftInset + editorTitleBar::labelGap * input.scale : 0.0f;
  geometry.brandLeft = std::round(std::max(editorTitleBar::markLeft * input.scale, inset));
  geometry.mark = { geometry.brandLeft, std::round((geometry.height - markSize) * 0.5f), markSize, markSize };

  geometry.buttonsLeft = input.width;
  if (!input.windowButtons)
  {
    return geometry;
  }

  const float width = scaled(editorTitleBar::buttonWidth);
  const float height = scaled(editorTitleBar::buttonHeight);
  const float gap = scaled(editorTitleBar::buttonGap);
  const float top = std::round((geometry.height - height) * 0.5f);

  const float closeLeft = input.width - scaled(editorTitleBar::buttonRightMargin) - width;
  geometry.close = { closeLeft, top, width, height };
  geometry.maximize = { closeLeft - gap - width, top, width, height };
  geometry.minimize = { geometry.maximize.x - gap - width, top, width, height };
  geometry.buttonsLeft = geometry.minimize.x;

  return geometry;
}

// The x that centers a label in the bar, kept inside [minLeft, maxRight]; nullopt when the label is wider than
// that span.
[[nodiscard]] inline std::optional<float> centeredLabelX(const float barWidth,
                                                         const float labelWidth,
                                                         const float minLeft,
                                                         const float maxRight)
{
  if (labelWidth > maxRight - minLeft)
  {
    return std::nullopt;
  }

  const float centered = (barWidth - labelWidth) * 0.5f;

  return std::clamp(centered, minLeft, maxRight - labelWidth);
}

#endif //EDITORTITLEBARLAYOUT_H
