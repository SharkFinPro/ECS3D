#include "EditorApp.h"
#include <EditorConnectionState.h>
#include <EditorTheme.h>
#include <EditorTitleBarLayout.h>
#include <AssetBrowserPanel.h>
#include <SaveUI.h>
#include <Log.h>
#include <VulkanEngine/VulkanEngine.h>
#include <VulkanEngine/components/assets/AssetManager.h>
#include <VulkanEngine/components/assets/textures/Texture2D.h>
#include <VulkanEngine/components/window/TitleBar.h>
#include <VulkanEngine/components/window/Window.h>
#include <imgui.h>
#include <imgui_internal.h>
#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cstddef>
#include <exception>
#include <system_error>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

struct TitleBarFrame
{
  ImDrawList* drawList = nullptr;
  ImVec2 origin;
  float scale = 1.0f;
  float width = 0.0f;
  float textTop = 0.0f;
  EditorTitleBarGeometry geometry;

  // Menus are drawn only while the GUI is; an open one closes when the window system handled the window.
  bool showMenus = true;
  bool dismissMenus = false;
};

namespace
{
constexpr const char* markPath = "assets/editor/editor-mark.png";

vke::TitleBarRect toRect(const TitleBarBox& box)
{
  return { box.x, box.y, box.width, box.height };
}

ImVec2 snap(const ImVec2 point)
{
  return { std::round(point.x), std::round(point.y) };
}

// Round caps, which ImDrawList lines do not have.
void strokeLine(ImDrawList* drawList, const ImVec2 from, const ImVec2 to, const ImU32 color, const float thickness)
{
  drawList->AddLine(from, to, color, thickness);
  drawList->AddCircleFilled(from, thickness * 0.5f, color);
  drawList->AddCircleFilled(to, thickness * 0.5f, color);
}

void drawMinimizeGlyph(ImDrawList* drawList, const ImVec2 center, const float scale, const ImU32 color)
{
  strokeLine(drawList, { center.x - 5.0f * scale, center.y }, { center.x + 5.0f * scale, center.y }, color,
             1.3f * scale);
}

void drawMaximizeGlyph(ImDrawList* drawList, const ImVec2 center, const float scale, const ImU32 color)
{
  const ImVec2 min = snap({ center.x - 4.5f * scale, center.y - 4.5f * scale });
  drawList->AddRect(min, { min.x + 9.0f * scale, min.y + 9.0f * scale }, color, 2.0f * scale, 0, 1.3f * scale);
}

void drawRestoreGlyph(ImDrawList* drawList, const ImVec2 center, const float scale, const ImU32 color)
{
  const float stroke = 1.3f * scale;
  const ImVec2 origin = snap({ center.x - 5.5f * scale, center.y - 5.5f * scale });
  drawList->AddRect({ origin.x, origin.y + 3.5f * scale }, { origin.x + 7.5f * scale, origin.y + 11.0f * scale },
                    color, 2.0f * scale, 0, stroke);

  drawList->PathLineTo({ origin.x + 3.5f * scale, origin.y + 1.5f * scale });
  drawList->PathLineTo({ origin.x + 7.5f * scale, origin.y + 1.5f * scale });
  drawList->PathArcTo({ origin.x + 7.5f * scale, origin.y + 3.5f * scale }, 2.0f * scale, -IM_PI * 0.5f, 0.0f);
  drawList->PathLineTo({ origin.x + 9.5f * scale, origin.y + 7.5f * scale });
  drawList->PathStroke(color, 0, stroke);
}

void drawCloseGlyph(ImDrawList* drawList, const ImVec2 center, const float scale, const ImU32 color)
{
  strokeLine(drawList, { center.x - 5.0f * scale, center.y - 5.0f * scale },
             { center.x + 5.0f * scale, center.y + 5.0f * scale }, color, 1.25f * scale);
  strokeLine(drawList, { center.x - 5.0f * scale, center.y + 5.0f * scale },
             { center.x + 5.0f * scale, center.y - 5.0f * scale }, color, 1.25f * scale);
}

void drawGlyph(ImDrawList* drawList, const vke::TitleBarControl control, const ImVec2 center, const float scale,
               const bool maximized, const ImU32 color)
{
  switch (control)
  {
    case vke::TitleBarControl::minimize:
      drawMinimizeGlyph(drawList, center, scale, color);
      break;

    case vke::TitleBarControl::maximize:
      if (maximized)
      {
        drawRestoreGlyph(drawList, center, scale, color);
      }
      else
      {
        drawMaximizeGlyph(drawList, center, scale, color);
      }
      break;

    case vke::TitleBarControl::close:
      drawCloseGlyph(drawList, center, scale, color);
      break;
  }
}

// The engine handles the click; this only paints the button from its hover and press state.
void drawWindowButton(ImDrawList* drawList, const vke::Window& window, const vke::TitleBarControl control,
                      const TitleBarBox& box, const ImVec2 barOrigin, const float scale)
{
  const vke::TitleBarControlState state = window.getTitleBarControlState(control);
  const ImVec2 min { barOrigin.x + box.x, barOrigin.y + box.y };
  const ImVec2 max { barOrigin.x + box.right(), barOrigin.y + box.bottom() };

  ImU32 glyph = ImGui::GetColorU32(theme::t2);
  if (state.hovered || state.pressed)
  {
    const bool isClose = control == vke::TitleBarControl::close;
    const ImVec4& fill = isClose ? theme::danger : state.pressed ? theme::line2 : theme::hover;
    drawList->AddRectFilled(min, max, ImGui::GetColorU32(fill), std::round(editorTitleBar::buttonCornerRadius * scale));
    glyph = isClose ? IM_COL32_WHITE : ImGui::GetColorU32(theme::t1);
  }

  const ImVec2 center { (min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f };
  drawGlyph(drawList, control, center, scale, window.isMaximized(), glyph);
}

constexpr std::array<const char*, 4> menuLabels { "File", "Edit", "Assets", "Window" };
constexpr std::array<const char*, 4> menuButtonIds { "##FileButton", "##EditButton", "##AssetsButton",
                                                     "##WindowButton" };
constexpr std::array<const char*, 4> menuPopupIds { "##FileMenu", "##EditMenu", "##AssetsMenu", "##WindowMenu" };

EditorTitleBarGeometry geometryFor(const vke::Window& window, const float width)
{
  const vke::TitleBarCapabilities capabilities = window.getTitleBarCapabilities();
  const float leftInset = capabilities.systemControls
    ? capabilities.systemControlsArea.x + capabilities.systemControlsArea.width
    : 0.0f;

  return layoutEditorTitleBar({
    .width = width,
    .scale = window.getContentScale(),
    .leftInset = leftInset,
    .windowButtons = capabilities.customTitleBar && !capabilities.systemControls
  });
}

float menusLeft(const std::vector<TitleBarBox>& boxes)
{
  return boxes.empty() ? 0.0f : boxes.front().x;
}

float menusRight(const std::vector<TitleBarBox>& boxes)
{
  return boxes.empty() ? 0.0f : boxes.back().right();
}

// The index of the menu whose popup is open, or -1.
int openMenuIndex()
{
  for (std::size_t i = 0; i < menuPopupIds.size(); ++i)
  {
    if (ImGui::IsPopupOpen(menuPopupIds[i]))
    {
      return static_cast<int>(i);
    }
  }

  return -1;
}

// Closes whichever dropdown is open; BeginPopup is false for the ones that are not.
void closeMenuPopups()
{
  for (const char* id : menuPopupIds)
  {
    if (ImGui::BeginPopup(id))
    {
      ImGui::CloseCurrentPopup();
      ImGui::EndPopup();
    }
  }
}

struct MenuPointer
{
  int hovered = -1;
  int clicked = -1;
};

// Lays an invisible button over each menu and returns the one the pointer is on and the one pressed this frame.
MenuPointer pointerOnMenus(const TitleBarFrame& frame, const std::vector<TitleBarBox>& boxes)
{
  MenuPointer pointer;
  for (std::size_t i = 0; i < boxes.size(); ++i)
  {
    ImGui::SetCursorScreenPos({ frame.origin.x + boxes[i].x, frame.origin.y + boxes[i].y });
    ImGui::InvisibleButton(menuButtonIds[i], { boxes[i].width, boxes[i].height });

    // An open dropdown has focus, and a focused popup hides every other window from the default hover, which would
    // stop one menu from switching to another. A modal and an active drag still block it.
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByPopup))
    {
      pointer.hovered = static_cast<int>(i);

      // On press, like a native menu bar, not on release.
      if (ImGui::IsMouseClicked(ImGuiMouseButton_Left))
      {
        pointer.clicked = pointer.hovered;
      }
    }
  }

  return pointer;
}

void drawMenuButton(const TitleBarFrame& frame, const TitleBarBox& box, const char* label, const bool lit)
{
  const ImVec2 min { frame.origin.x + box.x, frame.origin.y + box.y };
  if (lit)
  {
    frame.drawList->AddRectFilled(min, { min.x + box.width, min.y + box.height }, ImGui::GetColorU32(theme::hover),
                                  std::round(editorTitleBar::buttonCornerRadius * frame.scale));
  }

  frame.drawList->AddText({ min.x + std::round(editorTitleBar::menuPaddingX * frame.scale), frame.textTop },
                          ImGui::GetColorU32(lit ? theme::t1 : theme::t2), label);
}

void drawWindowButtons(const TitleBarFrame& frame, const vke::Window& window)
{
  const EditorTitleBarGeometry& geometry = frame.geometry;
  if (geometry.close.isEmpty())
  {
    return;
  }

  drawWindowButton(frame.drawList, window, vke::TitleBarControl::minimize, geometry.minimize, frame.origin, frame.scale);
  drawWindowButton(frame.drawList, window, vke::TitleBarControl::maximize, geometry.maximize, frame.origin, frame.scale);
  drawWindowButton(frame.drawList, window, vke::TitleBarControl::close, geometry.close, frame.origin, frame.scale);
}

void reportTitleBarLayout(vke::Window& window, const EditorTitleBarGeometry& geometry,
                          const std::vector<TitleBarBox>& boxes, const bool menuOpen)
{
  const TitleBarBox menus { menusLeft(boxes), 0.0f, menusRight(boxes) - menusLeft(boxes), geometry.height };
  const std::array interactive { toRect(titleBarInteractiveBox(menus, geometry.caption, menuOpen)) };

  window.setTitleBarLayout({
    .caption = toRect(geometry.caption),
    .minimizeButton = toRect(geometry.minimize),
    .maximizeButton = toRect(geometry.maximize),
    .closeButton = toRect(geometry.close),
    .interactive = std::span<const vke::TitleBarRect>(interactive)
  });
}
}

void EditorApp::loadTitleBarMark()
{
  std::error_code error;
  if (!std::filesystem::exists(markPath, error))
  {
    Log::warn(LogCategory::editor, std::string("The title bar mark is missing: ") + markPath);

    return;
  }

  try
  {
    m_titleBarMark = m_renderer->getAssetManager()->loadTexture(markPath, false);
  }
  catch (const std::exception& exception)
  {
    Log::warn(LogCategory::editor, std::string("Could not load the title bar mark: ") + exception.what());
  }
}

void EditorApp::displayFileMenuItems()
{
  // Save serializes the replicated project to disk; New/Open send it to the server (which reloads +
  // re-snapshots). New/Open are mutations, disabled on a read-only server; Save stays available.
  ImGui::BeginDisabled(!m_serverEditable);
  if (ImGui::MenuItem("New"))
  {
    m_saveUI->requestNewProject();
  }

  if (ImGui::MenuItem("Open"))
  {
    m_saveUI->requestOpen();
  }
  ImGui::EndDisabled();

  ImGui::Separator();

  ImGui::BeginDisabled(!m_saveUI->canSave());
  if (ImGui::MenuItem("Save", "Ctrl+S"))
  {
    static_cast<void>(m_saveUI->save());
  }

  if (ImGui::MenuItem("Save As...", "Ctrl+Shift+S"))
  {
    m_saveUI->saveAs();
  }
  ImGui::EndDisabled();
}

void EditorApp::displayTitleBar()
{
  const auto window = m_renderer->getWindow();
  ImGuiViewport* viewport = ImGui::GetMainViewport();
  const EditorTitleBarGeometry geometry = geometryFor(*window, viewport->Size.x);

  ImGui::PushStyleColor(ImGuiCol_WindowBg, theme::titleBar);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { 0.0f, 0.0f });

  constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
                                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNavFocus;
  const bool open = ImGui::BeginViewportSideBar("##EditorTitleBar", viewport, ImGuiDir_Up, geometry.height, flags);

  // Style is latched at Begin, so popping here keeps the bar's zero padding and colors off the popups below.
  ImGui::PopStyleVar(3);
  ImGui::PopStyleColor();

  const bool dismiss = nativeChromeActive(*window);
  std::vector<TitleBarBox> menuBoxes;
  if (open)
  {
    menuBoxes = drawTitleBar(*window, geometry, window->getContentScale(), viewport->Size.x, dismiss);
  }

  ImGui::End();

  if (window->getTitleBarCapabilities().customTitleBar)
  {
    reportTitleBarLayout(*window, geometry, menuBoxes, m_titleMenuOpenLastFrame >= 0);
  }
}

bool EditorApp::nativeChromeActive(const vke::Window& window)
{
  const ImGuiViewport* viewport = ImGui::GetMainViewport();
  const std::array<float, 4> rect { viewport->Pos.x, viewport->Pos.y, viewport->Size.x, viewport->Size.y };
  const bool moved = rect[0] != m_titleBarViewportRect[0] || rect[1] != m_titleBarViewportRect[1];
  const bool resized = rect[2] != m_titleBarViewportRect[2] || rect[3] != m_titleBarViewportRect[3];
  m_titleBarViewportRect = rect;

  bool controlPressed = false;
  for (const auto control : { vke::TitleBarControl::minimize, vke::TitleBarControl::maximize,
                              vke::TitleBarControl::close })
  {
    controlPressed = controlPressed || window.getTitleBarControlState(control).pressed;
  }

  return shouldDismissTitleMenu(moved, resized, controlPressed, ImGui::GetIO().AppFocusLost);
}

std::vector<TitleBarBox> EditorApp::drawTitleBar(const vke::Window& window, const EditorTitleBarGeometry& geometry,
                                                 const float scale, const float width, const bool dismissMenus)
{
  const ImVec2 origin = ImGui::GetWindowPos();
  const TitleBarFrame frame {
    .drawList = ImGui::GetWindowDrawList(),
    .origin = origin,
    .scale = scale,
    .width = width,
    .textTop = std::round(origin.y + (geometry.height - ImGui::GetFontSize()) * 0.5f),
    .geometry = geometry,
    .showMenus = m_shouldDisplayGui,
    .dismissMenus = dismissMenus
  };

  const float brandRight = drawTitleBarBrand(frame);
  const std::vector<TitleBarBox> menuBoxes = displayTitleBarMenus(frame, brandRight);
  drawTitleBarStatus(frame, std::max(menusRight(menuBoxes), brandRight));
  drawWindowButtons(frame, window);

  frame.drawList->AddRectFilled({ origin.x, origin.y + geometry.height - 1.0f },
                                { origin.x + width, origin.y + geometry.height }, ImGui::GetColorU32(theme::line));

  return menuBoxes;
}

float EditorApp::drawTitleBarBrand(const TitleBarFrame& frame) const
{
  const EditorTitleBarGeometry& geometry = frame.geometry;
  const ImVec2 origin = frame.origin;

  if (m_titleBarMark)
  {
    frame.drawList->AddImage(m_titleBarMark->getImGuiTexture(), { origin.x + geometry.mark.x, origin.y + geometry.mark.y },
                             { origin.x + geometry.mark.right(), origin.y + geometry.mark.bottom() });
  }

  const float labelGap = std::round(editorTitleBar::labelGap * frame.scale);
  const float brandX = origin.x + geometry.mark.right() + labelGap;
  const float editorX = brandX + ImGui::CalcTextSize("ECS3D").x + labelGap;
  frame.drawList->AddText({ brandX, frame.textTop }, ImGui::GetColorU32(theme::t1), "ECS3D");
  frame.drawList->AddText({ editorX, frame.textTop }, ImGui::GetColorU32(theme::t3), "Editor");

  const float brandRight = editorX + ImGui::CalcTextSize("Editor").x - origin.x;
  const TitleBarBox divider = titleBarDivider(brandRight, frame.scale, geometry.height);
  frame.drawList->AddRectFilled({ origin.x + divider.x, origin.y + divider.y },
                                { origin.x + divider.right(), origin.y + divider.bottom() },
                                ImGui::GetColorU32(theme::line));

  return brandRight;
}

std::vector<TitleBarBox> EditorApp::displayTitleBarMenus(const TitleBarFrame& frame, const float brandRight)
{
  if (!frame.showMenus)
  {
    closeMenuPopups();
    m_titleMenuOpenLastFrame = -1;

    return {};
  }

  std::array<float, 4> labelWidths {};
  for (std::size_t i = 0; i < menuLabels.size(); ++i)
  {
    labelWidths[i] = ImGui::CalcTextSize(menuLabels[i]).x;
  }

  const std::vector<TitleBarBox> boxes = layoutTitleBarMenus(labelWidths, titleBarMenusLeft(brandRight, frame.scale),
                                                             frame.scale, frame.geometry.height);

  const MenuPointer pointer = pointerOnMenus(frame, boxes);
  const int openNow = openMenuIndex();
  const int update = m_titleMenuState.update(m_titleMenuOpenLastFrame, openNow, pointer.hovered, pointer.clicked);
  const int next = frame.dismissMenus ? -1 : update;

  // OpenPopup at the bar's level replaces whatever dropdown is open, so only one shows at a time.
  if (next >= 0 && next != openNow)
  {
    ImGui::OpenPopup(menuPopupIds[static_cast<std::size_t>(next)]);
  }

  for (std::size_t i = 0; i < boxes.size(); ++i)
  {
    const int index = static_cast<int>(i);
    drawMenuButton(frame, boxes[i], menuLabels[i], index == next || (next < 0 && index == pointer.hovered));
    displayTitleBarMenuPopup(frame, boxes[i], index, next);
  }

  m_titleMenuOpenLastFrame = openMenuIndex();

  return boxes;
}

void EditorApp::displayTitleBarMenuPopup(const TitleBarFrame& frame, const TitleBarBox& button, const int index,
                                         const int next)
{
  const float scale = frame.scale;
  ImGui::SetNextWindowPos({ frame.origin.x + button.x,
                            frame.origin.y + frame.geometry.height + std::round(editorTitleBar::popupOffset * scale) });
  ImGui::SetNextWindowSizeConstraints({ menuPopupMinWidth(scale), 0.0f }, { FLT_MAX, FLT_MAX });
  if (!ImGui::BeginPopup(menuPopupIds[static_cast<std::size_t>(index)]))
  {
    return;
  }

  if (index == next)
  {
    displayTitleBarMenuItems(index);
  }
  else
  {
    ImGui::CloseCurrentPopup();
  }

  ImGui::EndPopup();
}

void EditorApp::displayTitleBarMenuItems(const int index)
{
  switch (index)
  {
    case 0:
      displayFileMenuItems();
      break;

    case 1:
      displayEditMenuItems();
      break;

    case 2:
      m_assetBrowser->displayMenuItems();
      break;

    default:
      displayWindowMenuItems();
      break;
  }
}

float EditorApp::drawTitleBarBadge(const TitleBarFrame& frame, const float rightLimit, const float leftLimit) const
{
  const char* badge = editorConnectionBadge(m_connectionTracker.state());
  if (!badge || m_serverEditable)
  {
    return rightLimit;
  }

  const float scale = frame.scale;
  const float chipHeight = std::round(editorTitleBar::badgeHeight * scale);
  const float chipPadding = std::round(editorTitleBar::badgePaddingX * scale);
  const float chipWidth = std::round(ImGui::CalcTextSize(badge).x + 2.0f * chipPadding);
  const ImVec2 chipMin { rightLimit - chipWidth,
                         frame.origin.y + std::round((frame.geometry.height - chipHeight) * 0.5f) };
  if (chipMin.x < leftLimit)
  {
    return rightLimit;
  }

  ImVec4 fill = theme::scriptAmber;
  fill.w = editorTitleBar::badgeFillAlpha;
  frame.drawList->AddRectFilled(chipMin, { chipMin.x + chipWidth, chipMin.y + chipHeight }, ImGui::GetColorU32(fill),
                                std::round(editorTitleBar::buttonCornerRadius * scale));
  frame.drawList->AddText({ chipMin.x + chipPadding, frame.textTop }, ImGui::GetColorU32(theme::scriptAmber), badge);

  return chipMin.x - std::round(editorTitleBar::menuGap * scale);
}

// A persistent status chip, right-aligned, whenever the editor cannot edit (its text names why), and the centered
// label of a project that is not saved to a folder yet.
void EditorApp::drawTitleBarStatus(const TitleBarFrame& frame, const float menusRight)
{
  const float gap = std::round(editorTitleBar::menuGap * frame.scale);
  const float rightLimit = drawTitleBarBadge(frame, frame.origin.x + frame.geometry.buttonsLeft - gap,
                                             frame.origin.x + menusRight + gap);

  const std::optional<std::string> title = m_saveUI->documentTitle();
  if (!title)
  {
    return;
  }

  const float titleWidth = ImGui::CalcTextSize(title->c_str()).x;
  const auto x = centeredLabelX(frame.width, titleWidth, menusRight + gap, rightLimit - frame.origin.x);
  if (x)
  {
    frame.drawList->AddText({ frame.origin.x + *x, frame.textTop }, ImGui::GetColorU32(theme::t2), title->c_str());
  }
}
