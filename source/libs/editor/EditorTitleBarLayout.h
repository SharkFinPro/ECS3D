#ifndef EDITORTITLEBARLAYOUT_H
#define EDITORTITLEBARLAYOUT_H

#include <algorithm>
#include <cmath>
#include <optional>
#include <span>
#include <vector>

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

  // The menus are ghost buttons shaped like the window buttons, set off from the brand by a divider.
  inline constexpr float menuPaddingX = 10.0f;
  inline constexpr float dividerGapBefore = 12.0f;
  inline constexpr float dividerGapAfter = 8.0f;
  inline constexpr float dividerHeight = 16.0f;
  inline constexpr float dividerWidth = 1.0f;
  inline constexpr float popupOffset = 2.0f;
  inline constexpr float menuPopupMinWidth = 180.0f;

  // The read-only status chip.
  inline constexpr float badgeHeight = 22.0f;
  inline constexpr float badgePaddingX = 8.0f;
  inline constexpr float badgeFillAlpha = 0.15f;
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

// The vertical rule between the brand and the menus.
[[nodiscard]] inline TitleBarBox titleBarDivider(const float brandRight, const float scale, const float barHeight)
{
  const float height = std::round(editorTitleBar::dividerHeight * scale);

  return { std::round(brandRight + editorTitleBar::dividerGapBefore * scale), std::round((barHeight - height) * 0.5f),
           editorTitleBar::dividerWidth, height };
}

// Where the first menu starts: past the divider and its gap.
[[nodiscard]] inline float titleBarMenusLeft(const float brandRight, const float scale)
{
  return std::round(titleBarDivider(brandRight, scale, 0.0f).right() + editorTitleBar::dividerGapAfter * scale);
}

// The narrowest a menu's popup gets, so a short menu does not hug its labels.
[[nodiscard]] inline float menuPopupMinWidth(const float scale)
{
  return std::round(editorTitleBar::menuPopupMinWidth * scale);
}

// One button box per label, laid left to right from `left`, vertically centered in the bar.
[[nodiscard]] inline std::vector<TitleBarBox> layoutTitleBarMenus(const std::span<const float> labelWidths,
                                                                  const float left,
                                                                  const float scale,
                                                                  const float barHeight)
{
  const float height = std::round(editorTitleBar::buttonHeight * scale);
  const float top = std::round((barHeight - height) * 0.5f);
  const float padding = editorTitleBar::menuPaddingX * scale;
  const float gap = std::round(editorTitleBar::buttonGap * scale);

  std::vector<TitleBarBox> boxes;
  boxes.reserve(labelWidths.size());

  float x = std::round(left);
  for (const float labelWidth : labelWidths)
  {
    const float width = std::round(labelWidth + 2.0f * padding);
    boxes.push_back({ x, top, width, height });
    x += width + gap;
  }

  return boxes;
}

// Decides which title bar menu is open, as a classic menu bar does: with none open, hovering only highlights and a click
// opens; with one open, hovering another button switches to it. An open menu stays open when the pointer leaves it, and
// only ImGui closes it (a click outside, an item, Escape). All ids are -1 for none, and the result is a single menu, so
// two dropdowns are never asked for at once.
class TitleMenuState
{
public:
  // openNow is after ImGui's own closing this frame. Returns the menu to have open after this frame.
  [[nodiscard]] int update(const int openLastFrame, const int openNow, const int hovered, const int clicked)
  {
    // A press on the open menu's own button closes it. ImGui usually does that at the end of the press frame, which
    // the next frame sees as the menu vanishing under the pointer; either way it stays closed until the pointer
    // leaves, so it does not spring back open.
    const bool closedUnderPointer = openLastFrame >= 0 && openNow < 0 && hovered == openLastFrame;
    const bool clickedOpenMenu = openNow >= 0 && clicked == openNow;
    if (closedUnderPointer || clickedOpenMenu)
    {
      m_suppressed = closedUnderPointer ? hovered : clicked;

      return -1;
    }

    if (hovered != m_suppressed)
    {
      m_suppressed = -1;
    }

    if (clicked >= 0 && clicked != m_suppressed)
    {
      return clicked;
    }

    if (openNow >= 0 && hovered >= 0 && hovered != m_suppressed)
    {
      return hovered;
    }

    return openNow;
  }

private:
  int m_suppressed = -1;
};

// Whether an open menu should close because the window system handled something ImGui never sees: the window moved or
// resized, a window button was pressed, or the window lost focus.
[[nodiscard]] inline bool shouldDismissTitleMenu(const bool moved, const bool resized, const bool controlPressed,
                                                 const bool focusLost)
{
  return moved || resized || controlPressed || focusLost;
}

// The rectangle the window system leaves to the application. It is the menus, so the rest of the caption drags the
// window; while a menu is open it is the whole bar, so a press anywhere on the bar reaches ImGui and dismisses the
// menu, as it does in a native menu. The window buttons and resize edges stay native either way.
[[nodiscard]] inline TitleBarBox titleBarInteractiveBox(const TitleBarBox& menus, const TitleBarBox& caption,
                                                        const bool menuOpen)
{
  return menuOpen ? caption : menus;
}

#endif //EDITORTITLEBARLAYOUT_H
