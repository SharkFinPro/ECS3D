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
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace
{
constexpr const char* markPath = "assets/editor/editor-mark.png";
constexpr float pi = 3.14159265358979f;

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

void drawGlyph(ImDrawList* drawList, const vke::TitleBarControl control, const ImVec2 center, const float scale,
               const bool maximized, const ImU32 color)
{
  const float stroke = 1.3f * scale;

  switch (control)
  {
    case vke::TitleBarControl::minimize:
      strokeLine(drawList, { center.x - 5.0f * scale, center.y }, { center.x + 5.0f * scale, center.y }, color,
                 stroke);
      break;

    case vke::TitleBarControl::maximize:
      if (maximized)
      {
        const ImVec2 origin = snap({ center.x - 5.5f * scale, center.y - 5.5f * scale });
        drawList->AddRect({ origin.x, origin.y + 3.5f * scale }, { origin.x + 7.5f * scale, origin.y + 11.0f * scale },
                          color, 2.0f * scale, 0, stroke);

        drawList->PathLineTo({ origin.x + 3.5f * scale, origin.y + 1.5f * scale });
        drawList->PathLineTo({ origin.x + 7.5f * scale, origin.y + 1.5f * scale });
        drawList->PathArcTo({ origin.x + 7.5f * scale, origin.y + 3.5f * scale }, 2.0f * scale, -pi * 0.5f, 0.0f);
        drawList->PathLineTo({ origin.x + 9.5f * scale, origin.y + 7.5f * scale });
        drawList->PathStroke(color, 0, stroke);
      }
      else
      {
        const ImVec2 min = snap({ center.x - 4.5f * scale, center.y - 4.5f * scale });
        drawList->AddRect(min, { min.x + 9.0f * scale, min.y + 9.0f * scale }, color, 2.0f * scale, 0, stroke);
      }
      break;

    case vke::TitleBarControl::close:
      strokeLine(drawList, { center.x - 5.0f * scale, center.y - 5.0f * scale },
                 { center.x + 5.0f * scale, center.y + 5.0f * scale }, color, 1.25f * scale);
      strokeLine(drawList, { center.x - 5.0f * scale, center.y + 5.0f * scale },
                 { center.x + 5.0f * scale, center.y - 5.0f * scale }, color, 1.25f * scale);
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
}

void EditorApp::loadTitleBarMark()
{
  if (!std::filesystem::exists(markPath))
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

  if (ImGui::MenuItem("Save", "Ctrl+S"))
  {
    static_cast<void>(m_saveUI->save());
  }

  if (ImGui::MenuItem("Save As...", "Ctrl+Shift+S"))
  {
    m_saveUI->saveAs();
  }
}

void EditorApp::displayTitleBar()
{
  const auto window = m_renderer->getWindow();
  const vke::TitleBarCapabilities capabilities = window->getTitleBarCapabilities();
  const float scale = window->getContentScale();
  ImGuiViewport* viewport = ImGui::GetMainViewport();

  const EditorTitleBarGeometry geometry = layoutEditorTitleBar({
    .width = viewport->Size.x,
    .scale = scale,
    .leftInset = capabilities.systemControls
      ? capabilities.systemControlsArea.x + capabilities.systemControlsArea.width
      : 0.0f,
    .windowButtons = capabilities.customTitleBar && !capabilities.systemControls
  });

  const float height = geometry.height;
  const float gap = std::round(editorTitleBar::menuGap * scale);
  std::vector<TitleBarBox> menuBoxes;

  ImGui::PushStyleColor(ImGuiCol_WindowBg, theme::titleBar);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { 0.0f, 0.0f });

  constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
                                     ImGuiWindowFlags_NoSavedSettings;
  const bool open = ImGui::BeginViewportSideBar("##EditorTitleBar", viewport, ImGuiDir_Up, height, flags);

  // Style is latched at Begin, so popping here keeps the bar's zero padding and colors off the popups below.
  ImGui::PopStyleVar(3);
  ImGui::PopStyleColor();

  if (open)
  {
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const ImVec2 origin = ImGui::GetWindowPos();
    const float textTop = std::round(origin.y + (height - ImGui::GetFontSize()) * 0.5f);

    if (m_titleBarMark)
    {
      drawList->AddImage(m_titleBarMark->getImGuiTexture(), { origin.x + geometry.mark.x, origin.y + geometry.mark.y },
                         { origin.x + geometry.mark.right(), origin.y + geometry.mark.bottom() });
    }

    const float labelGap = std::round(editorTitleBar::labelGap * scale);
    const float brandX = origin.x + geometry.mark.right() + labelGap;
    const float editorX = brandX + ImGui::CalcTextSize("ECS3D").x + labelGap;
    drawList->AddText({ brandX, textTop }, ImGui::GetColorU32(theme::t1), "ECS3D");
    drawList->AddText({ editorX, textTop }, ImGui::GetColorU32(theme::t3), "Editor");

    const float brandRight = editorX + ImGui::CalcTextSize("Editor").x - origin.x;
    const TitleBarBox divider = titleBarDivider(brandRight, scale, height);
    drawList->AddRectFilled({ origin.x + divider.x, origin.y + divider.y },
                            { origin.x + divider.right(), origin.y + divider.bottom() },
                            ImGui::GetColorU32(theme::line));

    constexpr std::array<const char*, 4> menuLabels { "File", "Edit", "Assets", "Window" };
    constexpr std::array<const char*, 4> menuButtonIds { "##FileButton", "##EditButton", "##AssetsButton",
                                                         "##WindowButton" };
    constexpr std::array<const char*, 4> menuPopupIds { "##FileMenu", "##EditMenu", "##AssetsMenu", "##WindowMenu" };

    std::array<float, 4> labelWidths {};
    for (std::size_t i = 0; i < menuLabels.size(); ++i)
    {
      labelWidths[i] = ImGui::CalcTextSize(menuLabels[i]).x;
    }
    menuBoxes = layoutTitleBarMenus(labelWidths, titleBarMenusLeft(brandRight, scale), scale, height);

    int hovered = -1;
    int clicked = -1;
    int openNow = -1;
    for (int i = 0; i < static_cast<int>(menuBoxes.size()); ++i)
    {
      const TitleBarBox& box = menuBoxes[static_cast<std::size_t>(i)];
      ImGui::SetCursorScreenPos({ origin.x + box.x, origin.y + box.y });
      ImGui::InvisibleButton(menuButtonIds[static_cast<std::size_t>(i)], { box.width, box.height });

      // An open popup would otherwise hide the buttons from hover, and hover is how a menu switches.
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByPopup))
      {
        hovered = i;
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left))
        {
          clicked = i;
        }
      }

      if (ImGui::IsPopupOpen(menuPopupIds[static_cast<std::size_t>(i)]))
      {
        openNow = i;
      }
    }

    const int next = nextOpenTitleMenu(m_titleMenuOpenLastFrame, openNow, clicked, hovered);
    if (next >= 0 && next != openNow)
    {
      ImGui::OpenPopup(menuPopupIds[static_cast<std::size_t>(next)]);
    }

    for (int i = 0; i < static_cast<int>(menuBoxes.size()); ++i)
    {
      const auto index = static_cast<std::size_t>(i);
      const TitleBarBox& box = menuBoxes[index];
      const bool active = i == next || (i == hovered && next < 0);
      if (active)
      {
        drawList->AddRectFilled({ origin.x + box.x, origin.y + box.y }, { origin.x + box.right(), origin.y + box.bottom() },
                                ImGui::GetColorU32(theme::hover), std::round(editorTitleBar::buttonCornerRadius * scale));
      }

      drawList->AddText({ origin.x + box.x + std::round(editorTitleBar::menuPaddingX * scale), textTop },
                        ImGui::GetColorU32(active ? theme::t1 : theme::t2), menuLabels[index]);

      ImGui::SetNextWindowPos({ origin.x + box.x, origin.y + height + std::round(editorTitleBar::popupOffset * scale) });
      ImGui::SetNextWindowSizeConstraints({ menuPopupMinWidth(scale), 0.0f }, { FLT_MAX, FLT_MAX });
      if (ImGui::BeginPopup(menuPopupIds[index]))
      {
        if (i != next)
        {
          ImGui::CloseCurrentPopup();
        }
        else if (i == 0)
        {
          displayFileMenuItems();
        }
        else if (i == 1)
        {
          displayEditMenuItems();
        }
        else if (i == 2)
        {
          m_assetBrowser->displayMenuItems();
        }
        else
        {
          displayWindowMenuItems();
        }

        ImGui::EndPopup();
      }
    }

    m_titleMenuOpenLastFrame = -1;
    for (int i = 0; i < static_cast<int>(menuBoxes.size()); ++i)
    {
      if (ImGui::IsPopupOpen(menuPopupIds[static_cast<std::size_t>(i)]))
      {
        m_titleMenuOpenLastFrame = i;
      }
    }

    float rightLimit = origin.x + geometry.buttonsLeft - gap;

    // A persistent status chip, right-aligned, whenever the editor cannot edit; the text names why.
    if (const char* badge = editorConnectionBadge(m_connectionTracker.state()); badge && !m_serverEditable)
    {
      const float chipHeight = std::round(editorTitleBar::badgeHeight * scale);
      const float chipPadding = std::round(editorTitleBar::badgePaddingX * scale);
      const float chipWidth = std::round(ImGui::CalcTextSize(badge).x + 2.0f * chipPadding);
      const ImVec2 chipMin { rightLimit - chipWidth, origin.y + std::round((height - chipHeight) * 0.5f) };

      ImVec4 fill = theme::scriptAmber;
      fill.w = editorTitleBar::badgeFillAlpha;
      drawList->AddRectFilled(chipMin, { chipMin.x + chipWidth, chipMin.y + chipHeight }, ImGui::GetColorU32(fill),
                              std::round(editorTitleBar::buttonCornerRadius * scale));
      drawList->AddText({ chipMin.x + chipPadding, textTop }, ImGui::GetColorU32(theme::scriptAmber), badge);
      rightLimit = chipMin.x - gap;
    }

    if (const std::optional<std::string> title = m_saveUI->documentTitle())
    {
      const float menusRight = menuBoxes.empty() ? 0.0f : menuBoxes.back().right();
      const float titleWidth = ImGui::CalcTextSize(title->c_str()).x;
      if (const auto x = centeredLabelX(viewport->Size.x, titleWidth, menusRight + gap, rightLimit - origin.x))
      {
        drawList->AddText({ origin.x + *x, textTop }, ImGui::GetColorU32(theme::t2), title->c_str());
      }
    }

    if (!geometry.close.isEmpty())
    {
      drawWindowButton(drawList, *window, vke::TitleBarControl::minimize, geometry.minimize, origin, scale);
      drawWindowButton(drawList, *window, vke::TitleBarControl::maximize, geometry.maximize, origin, scale);
      drawWindowButton(drawList, *window, vke::TitleBarControl::close, geometry.close, origin, scale);
    }

    drawList->AddRectFilled({ origin.x, origin.y + height - 1.0f }, { origin.x + viewport->Size.x, origin.y + height },
                            ImGui::GetColorU32(theme::line));
  }

  ImGui::End();

  if (capabilities.customTitleBar)
  {
    const float menusLeft = menuBoxes.empty() ? 0.0f : menuBoxes.front().x;
    const float menusRight = menuBoxes.empty() ? 0.0f : menuBoxes.back().right();
    const std::array interactive {
      vke::TitleBarRect { menusLeft, 0.0f, menusRight - menusLeft, height }
    };

    window->setTitleBarLayout({
      .caption = toRect(geometry.caption),
      .minimizeButton = toRect(geometry.minimize),
      .maximizeButton = toRect(geometry.maximize),
      .closeButton = toRect(geometry.close),
      .interactive = std::span<const vke::TitleBarRect>(interactive)
    });
  }
}
