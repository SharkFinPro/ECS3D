#ifndef ECS3D_EDITORTHEME_H
#define ECS3D_EDITORTHEME_H

#include <imgui.h>
#include <algorithm>
#include <array>
#include <cstring>
#include <vector>

// Design tokens + global style for the ECS3D editor (see "ECS3D Editor.dc" mockup).
// Both the global ImGuiStyle (setupImGuiStyle) and the custom widgets in GuiComponents.h pull their
// colors from here so they stay consistent. Fonts and the custom title bar are intentionally out of scope.
namespace theme {
  inline ImVec4 v4(const int r, const int g, const int b, const int a = 255)
  {
    return { r / 255.0f, g / 255.0f, b / 255.0f, a / 255.0f };
  }

  // --- palette (mirrors the CSS custom properties in the mockup) ---
  // The compiled-in values live here and nowhere else. The tokens below are mutable so the Appearance
  // settings can override them - every widget reads them at draw time, so an assignment takes effect on
  // the next frame - and these are what a reset restores.
  namespace defaults {
    inline const ImVec4 bg      = v4(20, 21, 24);    // --bg
    inline const ImVec4 panel   = v4(28, 29, 34);    // --panel
    inline const ImVec4 head    = v4(38, 41, 50);    // --head
    inline const ImVec4 inset   = v4(15, 16, 19);    // --inset
    inline const ImVec4 hover   = v4(35, 38, 46);    // --hover
    inline const ImVec4 line    = v4(42, 45, 53);    // --line
    inline const ImVec4 line2   = v4(54, 58, 68);    // --line2
    inline const ImVec4 t1      = v4(231, 232, 236); // --t1 primary text
    inline const ImVec4 t2      = v4(148, 152, 163); // --t2 secondary text
    inline const ImVec4 t3      = v4(100, 106, 118); // --t3 muted text

    // Accent (default cyan #1fb8d4). accdim is the translucent accent used for fills/glows.
    inline const ImVec4 accent  = v4(31, 184, 212);
    inline const ImVec4 accdim  = v4(31, 184, 212, 38);
    inline const ImVec4 accSoft = v4(31, 184, 212, 60);
    inline const ImVec4 onAcc   = v4(6, 34, 42);     // text/icon color on solid accent (#06222a)

    // Axis colors.
    inline const ImVec4 axisX   = v4(229, 86, 91);
    inline const ImVec4 axisY   = v4(92, 191, 106);
    inline const ImVec4 axisZ   = v4(77, 147, 245);

    // Danger (delete hover).
    inline const ImVec4 danger  = v4(229, 86, 91);

    // Chrome that applyStyle used to spell out inline. Named so that the palette the settings panel
    // edits is the whole palette: a light scheme built from the tokens above would otherwise leave
    // every title bar and the menu bar near-black, with light text on them.
    inline const ImVec4 titleBar    = v4(23, 24, 28);
    inline const ImVec4 headHover   = v4(44, 48, 58);
    inline const ImVec4 scrollHover = v4(71, 75, 85);
    inline const ImVec4 modalDim    = v4(10, 11, 13, 150);

    // GuiComponents.h chrome that used to be spelled out inline the same way. overlayHover/overlayIcon
    // are the floating viewport tool rail's hover wash and inactive icon color; cardBadgeBg/cardBadgeText
    // are the asset-card type badge's chip and label.
    inline const ImVec4 overlayHover  = v4(255, 255, 255, 26);
    inline const ImVec4 overlayIcon   = v4(207, 211, 218);
    inline const ImVec4 cardBadgeBg   = v4(13, 14, 16, 180);
    inline const ImVec4 cardBadgeText = v4(207, 211, 218);

    // Asset-type accent colors (used by the asset grid badges + the model renderer slots).
    inline const ImVec4 modelPurple = v4(167, 139, 250); // #a78bfa
    inline const ImVec4 scriptAmber = v4(230, 179, 90);  // #e6b35a
    inline const ImVec4 sceneGreen  = v4(92, 194, 133);  // #5cc285
    inline const ImVec4 prefabBlue  = v4(96, 165, 250);  // #60a5fa
    inline const ImVec4 audioPink   = v4(236, 122, 176); // #ec7ab0
  }

  // Defined after the defaults they copy, in the same header. Inline variables are only partially
  // ordered across translation units, but every unit that defines these defines them in this order, so
  // the default is always initialized first whichever unit ends up doing it.
  //
  // Mutable because the Appearance settings write to them - all except bg, which nothing reads yet and
  // which the panel therefore does not offer.
  inline ImVec4 bg      = defaults::bg;
  inline ImVec4 panel   = defaults::panel;
  inline ImVec4 head    = defaults::head;
  inline ImVec4 inset   = defaults::inset;
  inline ImVec4 hover   = defaults::hover;
  inline ImVec4 line    = defaults::line;
  inline ImVec4 line2   = defaults::line2;
  inline ImVec4 t1      = defaults::t1;
  inline ImVec4 t2      = defaults::t2;
  inline ImVec4 t3      = defaults::t3;

  inline ImVec4 accent  = defaults::accent;
  inline ImVec4 accdim  = defaults::accdim;
  inline ImVec4 accSoft = defaults::accSoft;
  inline ImVec4 onAcc   = defaults::onAcc;

  inline ImVec4 axisX   = defaults::axisX;
  inline ImVec4 axisY   = defaults::axisY;
  inline ImVec4 axisZ   = defaults::axisZ;

  inline ImVec4 danger  = defaults::danger;

  inline ImVec4 titleBar    = defaults::titleBar;
  inline ImVec4 headHover   = defaults::headHover;
  inline ImVec4 scrollHover = defaults::scrollHover;
  inline ImVec4 modalDim    = defaults::modalDim;

  inline ImVec4 overlayHover  = defaults::overlayHover;
  inline ImVec4 overlayIcon   = defaults::overlayIcon;
  inline ImVec4 cardBadgeBg   = defaults::cardBadgeBg;
  inline ImVec4 cardBadgeText = defaults::cardBadgeText;

  inline ImVec4 modelPurple = defaults::modelPurple;
  inline ImVec4 scriptAmber = defaults::scriptAmber;
  inline ImVec4 sceneGreen  = defaults::sceneGreen;
  inline ImVec4 prefabBlue  = defaults::prefabBlue;
  inline ImVec4 audioPink   = defaults::audioPink;

  // The palette as data, so the settings panel can list, persist and reset it without naming every
  // token. group orders the UI; key is the settings-file name and must not change once shipped. A token
  // added above becomes editable by adding one row here.
  struct Token {
    const char* group;
    const char* label;
    const char* key;
    ImVec4* value;
    const ImVec4* defaultValue;
  };

  inline const auto& tokens()
  {
    // to_array rather than a sized array: a count spelled out here is a second thing to keep right, and
    // getting it wrong upwards is not a compile error - it is a value-initialized Token whose key and
    // pointers are null, which the settings panel walks straight into.
    //
    // Rows are grouped for reading, but nothing depends on that ordering: the panel collects the
    // distinct groups rather than watching for the value to change from one row to the next.
    //
    // theme::bg is deliberately absent. It is the mockup's --bg and nothing in the tree reads it, so a
    // row for it would be a control that does nothing.
    static const auto list = std::to_array<Token>({
      { "Surfaces", "Panel",          "panel",       &panel,       &defaults::panel },
      { "Surfaces", "Header",         "head",        &head,        &defaults::head },
      { "Surfaces", "Header (hover)", "headHover",   &headHover,   &defaults::headHover },
      { "Surfaces", "Title bar",      "titleBar",    &titleBar,    &defaults::titleBar },
      { "Surfaces", "Inset",          "inset",       &inset,       &defaults::inset },
      { "Surfaces", "Hover",          "hover",       &hover,       &defaults::hover },
      { "Surfaces", "Line",           "line",        &line,        &defaults::line },
      { "Surfaces", "Line (strong)",  "line2",       &line2,       &defaults::line2 },
      { "Surfaces", "Scroll (hover)", "scrollHover", &scrollHover, &defaults::scrollHover },
      { "Surfaces", "Modal dim",      "modalDim",    &modalDim,    &defaults::modalDim },
      { "Surfaces", "Overlay (hover)", "overlayHover", &overlayHover, &defaults::overlayHover },
      { "Text",     "Primary",        "t1",          &t1,          &defaults::t1 },
      { "Text",     "Secondary",      "t2",          &t2,          &defaults::t2 },
      { "Text",     "Muted",          "t3",          &t3,          &defaults::t3 },
      { "Text",     "Overlay icon",   "overlayIcon", &overlayIcon, &defaults::overlayIcon },
      { "Accent",   "Accent",         "accent",      &accent,      &defaults::accent },
      { "Accent",   "Accent (dim)",   "accdim",      &accdim,      &defaults::accdim },
      { "Accent",   "Accent (soft)",  "accSoft",     &accSoft,     &defaults::accSoft },
      { "Accent",   "On accent",      "onAcc",       &onAcc,       &defaults::onAcc },
      { "Axes",     "X",              "axisX",       &axisX,       &defaults::axisX },
      { "Axes",     "Y",              "axisY",       &axisY,       &defaults::axisY },
      { "Axes",     "Z",              "axisZ",       &axisZ,       &defaults::axisZ },
      { "Status",   "Danger",         "danger",      &danger,      &defaults::danger },
      { "Assets",   "Model",          "modelPurple", &modelPurple, &defaults::modelPurple },
      { "Assets",   "Script",         "scriptAmber", &scriptAmber, &defaults::scriptAmber },
      { "Assets",   "Scene",          "sceneGreen",  &sceneGreen,  &defaults::sceneGreen },
      { "Assets",   "Prefab",         "prefabBlue",  &prefabBlue,  &defaults::prefabBlue },
      { "Assets",   "Audio",          "audioPink",   &audioPink,   &defaults::audioPink },
      { "Assets",   "Badge background", "cardBadgeBg",   &cardBadgeBg,   &defaults::cardBadgeBg },
      { "Assets",   "Badge text",       "cardBadgeText", &cardBadgeText, &defaults::cardBadgeText },
    });

    return list;
  }

  // The distinct groups in tokens(), in the order they first appear. The settings panel draws a pass
  // per group, so this is what decides the section order on the page.
  inline const std::vector<const char*>& groups()
  {
    static const std::vector<const char*> list = []
    {
      std::vector<const char*> found;
      for (const auto& token : tokens())
      {
        if (std::ranges::none_of(found, [&](const char* seen) { return std::strcmp(seen, token.group) == 0; }))
        {
          found.push_back(token.group);
        }
      }

      return found;
    }();

    return list;
  }

  inline ImU32 u32(const ImVec4& c) { return ImGui::ColorConvertFloat4ToU32(c); }

  // Applies the design tokens to the global ImGuiStyle. Call after the ImGui context is current.
  inline void applyStyle()
  {
    ImGuiStyle& s = ImGui::GetStyle();

    s.WindowPadding     = ImVec2(14.0f, 14.0f);
    s.FramePadding      = ImVec2(11.0f, 7.0f);
    s.ItemSpacing       = ImVec2(10.0f, 9.0f);
    s.ItemInnerSpacing  = ImVec2(8.0f, 6.0f);
    s.CellPadding       = ImVec2(8.0f, 6.0f);
    s.IndentSpacing     = 18.0f;
    s.ScrollbarSize     = 11.0f;
    s.GrabMinSize       = 12.0f;

    // The mockup leans on consistent ~6-7px rounding everywhere.
    s.WindowRounding    = 0.0f;   // docked panels stay square at their edges
    s.ChildRounding     = 7.0f;
    s.FrameRounding     = 6.0f;
    s.PopupRounding     = 8.0f;
    s.ScrollbarRounding = 7.0f;
    s.GrabRounding      = 6.0f;
    s.TabRounding       = 6.0f;

    s.WindowBorderSize  = 1.0f;
    s.ChildBorderSize   = 1.0f;
    s.FrameBorderSize   = 1.0f;
    s.PopupBorderSize   = 1.0f;
    s.TabBorderSize     = 0.0f;

    s.WindowMenuButtonPosition = ImGuiDir_None;
    s.WindowTitleAlign  = ImVec2(0.0f, 0.5f);

    ImVec4* c = s.Colors;
    c[ImGuiCol_Text]            = t1;
    c[ImGuiCol_TextDisabled]    = t3;
    c[ImGuiCol_WindowBg]        = panel;
    c[ImGuiCol_ChildBg]         = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_PopupBg]         = head;
    c[ImGuiCol_Border]          = line;
    c[ImGuiCol_BorderShadow]    = ImVec4(0, 0, 0, 0);

    c[ImGuiCol_FrameBg]         = inset;
    c[ImGuiCol_FrameBgHovered]  = inset;        // hover is signalled via border in the custom widgets
    c[ImGuiCol_FrameBgActive]   = inset;

    c[ImGuiCol_TitleBg]         = titleBar;
    c[ImGuiCol_TitleBgActive]   = titleBar;
    c[ImGuiCol_TitleBgCollapsed]= titleBar;
    c[ImGuiCol_MenuBarBg]       = titleBar;

    c[ImGuiCol_ScrollbarBg]     = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_ScrollbarGrab]   = line2;
    c[ImGuiCol_ScrollbarGrabHovered] = scrollHover;
    c[ImGuiCol_ScrollbarGrabActive]  = scrollHover;

    c[ImGuiCol_CheckMark]       = accent;
    c[ImGuiCol_SliderGrab]      = accent;
    c[ImGuiCol_SliderGrabActive]= accent;

    // Headers double as the component section bars (--head with accent hover).
    c[ImGuiCol_Header]          = head;
    c[ImGuiCol_HeaderHovered]   = headHover;
    c[ImGuiCol_HeaderActive]    = head;

    c[ImGuiCol_Button]          = head;
    c[ImGuiCol_ButtonHovered]   = hover;
    c[ImGuiCol_ButtonActive]    = line2;

    c[ImGuiCol_Separator]       = line;
    c[ImGuiCol_SeparatorHovered]= line2;
    c[ImGuiCol_SeparatorActive] = line2;

    c[ImGuiCol_ResizeGrip]        = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_ResizeGripHovered] = accSoft;
    c[ImGuiCol_ResizeGripActive]  = accent;

    c[ImGuiCol_Tab]               = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_TabHovered]        = hover;
    c[ImGuiCol_TabSelected]       = panel;
    c[ImGuiCol_TabDimmed]         = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_TabDimmedSelected] = panel;

    c[ImGuiCol_TextSelectedBg]  = accSoft;
    c[ImGuiCol_DragDropTarget]  = accent;
    c[ImGuiCol_NavHighlight]    = accent;
    c[ImGuiCol_ModalWindowDimBg]= modalDim;
  }
}

#endif //ECS3D_EDITORTHEME_H
