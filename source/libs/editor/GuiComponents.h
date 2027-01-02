#ifndef ECS3D_GUICOMPONENTS_H
#define ECS3D_GUICOMPONENTS_H

#include "AccentSliderLayout.h"
#include "DashedBoxLayout.h"
#include "EditorTheme.h"
#include <imgui.h>
#include <Log.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>

// Small shared ImGui widgets for the component editors, living in ECS3DEditorLib next to the handlers
// that use it.
//
// The widgets below the original xyzGui render with ImDrawList to match the "ECS3D Editor.dc" mockup
// (boxed axis fields, accent track sliders, pill badges, filled accent checkboxes). They are drop-in
// replacements for the stock ImGui calls in the component editors.
namespace gc {
  // ImGui's ctrl-click text entry accepts whatever the C float parser accepts, including inf and nan;
  // a non-finite value would be serialized as json null and make the file unreadable on load.
  inline bool acceptFinite(const char* label, float* value, const float previous)
  {
    if (std::isfinite(*value))
    {
      return true;
    }

    *value = previous;
    Log::warn(LogCategory::editor, std::string("Refused a non-finite value for ") + label);

    return false;
  }

  // The three-component form, for a color or vector widget that edits all of them at once.
  inline bool acceptFinite3(const char* label, float* values, const float* previous)
  {
    bool finite = true;
    for (int i = 0; i < 3; ++i)
    {
      finite = acceptFinite(label, &values[i], previous[i]) && finite;
    }

    return finite;
  }

  // A labelled X/Y/Z drag row. Returns true if any of the three was edited this frame.
  inline bool xyzGui(const char* label,
                     float* x,
                     float* y,
                     float* z,
                     const float sensitivity = 0.1f)
  {
    constexpr float DRAG_WIDTH = 80.0f;

    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);

    const float xyzWidth = 3 * (DRAG_WIDTH + ImGui::CalcTextSize("X ").x + ImGui::GetStyle().ItemSpacing.x);

    ImGui::SameLine(ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX() - xyzWidth);

    ImGui::PushItemWidth(DRAG_WIDTH);

    bool edited = false;

    ImGui::TextColored(theme::axisX, "X");
    ImGui::SameLine();
    edited |= ImGui::DragFloat("##X", x, sensitivity);
    ImGui::SameLine();

    ImGui::TextColored(theme::axisY, "Y");
    ImGui::SameLine();
    edited |= ImGui::DragFloat("##Y", y, sensitivity);
    ImGui::SameLine();

    ImGui::TextColored(theme::axisZ, "Z");
    ImGui::SameLine();
    edited |= ImGui::DragFloat("##Z", z, sensitivity);

    ImGui::PopItemWidth();

    return edited;
  }

  // ------------------------------------------------------------------------------------------------
  // Custom-drawn (ImDrawList) widgets
  // ------------------------------------------------------------------------------------------------

  // Minimum width of the secondary-text label column on the left of inspector rows.
  constexpr float kLabelColumn = 72.0f;

  // Packed colors ignore the style alpha that BeginDisabled lowers, so draw-list callers scale it in here.
  inline ImU32 u32Dimmed(ImVec4 c)
  {
    c.w *= ImGui::GetStyle().Alpha;
    return theme::u32(c);
  }

  inline void textWrappedColored(const ImVec4& color, const char* text)
  {
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextColored(color, "%s", text);
    ImGui::PopTextWrapPos();
  }

  inline void wrappedHint(const char* text)
  {
    textWrappedColored(ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled), text);
  }

  // Draws a muted row label and advances to the control column (at least kLabelColumn, but always past
  // the label text so the control never overlaps it).
  // Gap kept between the end of a row label and the start of its control.
  constexpr float kLabelGap = 22.0f;

  // Where rowLabel puts the control, in the window-local coordinates of ImGui::SameLine.
  [[nodiscard]] inline float rowLabelColumn(const char* label)
  {
    return std::max(kLabelColumn, ImGui::CalcTextSize(label).x + kLabelGap);
  }

  inline void rowLabel(const char* label)
  {
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(theme::t2, "%s", label);
    ImGui::SameLine(rowLabelColumn(label));
  }

  // Draws a rounded "pill" badge (e.g. the object count or the selected-object type chip) at the
  // current cursor and advances the cursor past it. Pure decoration, no interaction.
  inline void pill(const char* text, const ImVec4& textCol = theme::t2, const ImVec4& bgCol = theme::inset)
  {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 textSize = ImGui::CalcTextSize(text);
    const ImVec2 pad(9.0f, 3.0f);
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const ImVec2 size(textSize.x + pad.x * 2.0f, textSize.y + pad.y * 2.0f);

    dl->AddRectFilled(pos, ImVec2(pos.x + size.x, pos.y + size.y), u32Dimmed(bgCol), size.y * 0.5f);
    dl->AddText(ImVec2(pos.x + pad.x, pos.y + pad.y), u32Dimmed(textCol), text);

    ImGui::Dummy(size);
  }

  // Draws `text` to `dl` at `pos` with manual per-glyph letter spacing (ImGui has no tracking control),
  // optionally uppercasing each glyph. Returns the drawn width. Does not touch the ImGui cursor.
  inline float drawSpacedText(ImDrawList* dl, const ImVec2& pos, const ImU32 col, const char* text,
                              const float letterSpacing = 1.5f, const bool upper = false)
  {
    float x = pos.x;
    for (const char* c = text; *c; ++c)
    {
      const char glyph[2] = {
        upper ? static_cast<char>(std::toupper(static_cast<unsigned char>(*c))) : *c, '\0'
      };
      dl->AddText(ImVec2(x, pos.y), col, glyph);
      x += ImGui::CalcTextSize(glyph).x + letterSpacing;
    }
    return x - pos.x - letterSpacing;
  }

  // A small-caps panel/section label (uppercased, letter-spaced, muted) matching the mockup's
  // "OBJECTS" / "SELECTED OBJECT" / "SCRIPTS" headers. Advances the ImGui cursor past the label.
  // Returns its drawn width.
  inline float sectionLabel(const char* text, const float letterSpacing = 1.5f,
                            const ImVec4& col = theme::t2)
  {
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float width = drawSpacedText(ImGui::GetWindowDrawList(), pos, u32Dimmed(col), text,
                                       letterSpacing, true);
    ImGui::Dummy(ImVec2(width, ImGui::GetTextLineHeight()));
    return width;
  }

  // A filled-accent checkbox matching the mockup (rounded inset box, accent fill + check when on).
  // Behaves like ImGui::Checkbox: returns true on the frame the value changes. `mixed` draws a dash in
  // place of the check/empty states (a multi-selection where the selected objects disagree on this field);
  // a click from that state settles the whole selection to true - this widget's own rule, not something
  // ImGui's ImGuiItemFlags_MixedValue gives for free (that flag only changes the rendering).
  inline bool accentCheckbox(const char* label, bool* v, const bool mixed = false)
  {
    const float box = 18.0f;
    const float h = std::max(box, ImGui::GetFrameHeight());
    const ImVec2 pos = ImGui::GetCursorScreenPos();

    ImGui::PushID(label);
    const bool pressed = ImGui::InvisibleButton("##cb", ImVec2(ImGui::GetContentRegionAvail().x, h));
    ImGui::PopID();
    if (pressed)
    {
      *v = mixed ? true : !*v;
    }

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 boxMin(pos.x, pos.y + (h - box) * 0.5f);
    const ImVec2 boxMax(boxMin.x + box, boxMin.y + box);

    dl->AddRectFilled(boxMin, boxMax, u32Dimmed(!mixed && *v ? theme::accent : theme::inset), 5.0f);
    if (mixed)
    {
      dl->AddRect(boxMin, boxMax, u32Dimmed(theme::line2), 5.0f);
      dl->AddLine(ImVec2(boxMin.x + box * 0.24f, boxMin.y + box * 0.5f),
                  ImVec2(boxMax.x - box * 0.24f, boxMin.y + box * 0.5f), u32Dimmed(theme::accent), 2.2f);
    }
    else if (!*v)
    {
      dl->AddRect(boxMin, boxMax, u32Dimmed(theme::line2), 5.0f);
    }
    else
    {
      // Check mark.
      const ImU32 mark = u32Dimmed(theme::onAcc);
      const ImVec2 c0(boxMin.x + box * 0.26f, boxMin.y + box * 0.52f);
      const ImVec2 c1(boxMin.x + box * 0.44f, boxMin.y + box * 0.70f);
      const ImVec2 c2(boxMin.x + box * 0.76f, boxMin.y + box * 0.32f);
      dl->AddLine(c0, c1, mark, 2.2f);
      dl->AddLine(c1, c2, mark, 2.2f);
    }

    const ImVec2 ts = ImGui::CalcTextSize(label);
    dl->AddText(ImVec2(boxMax.x + 11.0f, pos.y + (h - ts.y) * 0.5f), u32Dimmed(theme::t1), label);

    return pressed;
  }

  // A single boxed axis field: rounded inset box with a colored axis letter and a borderless DragFloat.
  // `row` names the value the three axes belong to; it is not drawn, only used to say which field a
  // refused entry was for. `mixed` marks the underlying DragFloat as ImGuiItemFlags_MixedValue - it is a
  // stock ImGui::DragFloat call under the hood, so ImGui itself replaces the shown value with "-" and only
  // applies the edit once the user actually changes it.
  inline bool axisField(const char* row, const char* axis, const ImVec4& axisCol, float* v, float width,
                        float sensitivity, const bool mixed = false)
  {
    const float h = ImGui::GetFrameHeight();
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    const bool hovered = ImGui::IsMouseHoveringRect(pos, ImVec2(pos.x + width, pos.y + h));
    dl->AddRectFilled(pos, ImVec2(pos.x + width, pos.y + h), u32Dimmed(theme::inset), 5.0f);
    dl->AddRect(pos, ImVec2(pos.x + width, pos.y + h), u32Dimmed(hovered ? theme::line2 : theme::line), 5.0f);

    const float padX = 8.0f;
    const ImVec2 axisSize = ImGui::CalcTextSize(axis);
    dl->AddText(ImVec2(pos.x + padX, pos.y + (h - axisSize.y) * 0.5f), u32Dimmed(axisCol), axis);

    // Transparent DragFloat over the remaining width.
    const float previous = *v;
    ImGui::PushID(axis);
    ImGui::SetCursorScreenPos(ImVec2(pos.x + padX + axisSize.x, pos.y));
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
    ImGui::SetNextItemWidth(width - padX * 2.0f - axisSize.x);
    ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, mixed);
    const bool edited = ImGui::DragFloat("##v", v, sensitivity, 0.0f, 0.0f, "%.3f")
      && acceptFinite((std::string(row) + " " + axis).c_str(), v, previous);
    ImGui::PopItemFlag();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(3);
    ImGui::PopID();

    return edited;
  }

  // The two-axis form of xyzGuiBoxed.
  inline bool xyGuiBoxed(const char* label, float* x, float* y, const float sensitivity, const bool mixed)
  {
    rowLabel(label);

    const float gap = 6.0f;
    const float w = (ImGui::GetContentRegionAvail().x - gap) / 2.0f;

    bool edited = false;
    ImGui::PushID(label);
    edited |= axisField(label, "X", theme::axisX, x, w, sensitivity, mixed);
    ImGui::SameLine(0.0f, gap);
    edited |= axisField(label, "Y", theme::axisY, y, w, sensitivity, mixed);
    ImGui::PopID();

    return edited;
  }

  // Three equal-width axis fields across the rest of the line. `mixed` marks all three axes mixed together -
  // the vec3 is one serialize() key, so a disagreement is reported (and shown) at that whole-key granularity
  // rather than per axis.
  inline bool xyzFields(const char* label, float* x, float* y, float* z, const float sensitivity,
                        const bool mixed)
  {
    const float gap = 6.0f;
    const float avail = ImGui::GetContentRegionAvail().x;
    const float w = (avail - gap * 2.0f) / 3.0f;

    bool edited = false;
    ImGui::PushID(label);
    edited |= axisField(label, "X", theme::axisX, x, w, sensitivity, mixed);
    ImGui::SameLine(0.0f, gap);
    edited |= axisField(label, "Y", theme::axisY, y, w, sensitivity, mixed);
    ImGui::SameLine(0.0f, gap);
    edited |= axisField(label, "Z", theme::axisZ, z, w, sensitivity, mixed);
    ImGui::PopID();

    return edited;
  }

  // Boxed X/Y/Z row matching the mockup: label column, then the axis fields.
  inline bool xyzGuiBoxed(const char* label, float* x, float* y, float* z, const float sensitivity = 0.1f,
                          const bool mixed = false)
  {
    rowLabel(label);

    return xyzFields(label, x, y, z, sensitivity, mixed);
  }

  // xyzGuiBoxed with the label on its own line, for one long enough to leave the fields too narrow to read.
  inline bool xyzGuiStacked(const char* label, float* x, float* y, float* z, const float sensitivity,
                            const bool mixed)
  {
    textWrappedColored(theme::t2, label);

    return xyzFields(label, x, y, z, sensitivity, mixed);
  }

  // Simple vector icon set drawn with ImDrawList (stand-in for the mockup's Lucide icons; the icon
  // font is out of scope). Drawn centered in a `size`-wide box at `center`.
  enum class SecIcon { none, transform, model, rigid, collider, image, rotate, scale, pan,
                       script, scene, folder, plus, minus, light, block, rigidblock, sphere, player,
                       search, play, pause, stop, speaker, bone, filmStrip };

  inline void drawSecIcon(ImDrawList* dl, const ImVec2& center, const float size, const SecIcon icon,
                          const ImU32 col)
  {
    const float r = size * 0.5f;
    switch (icon)
    {
      case SecIcon::transform: // 4-way move cross
        dl->AddLine(ImVec2(center.x, center.y - r), ImVec2(center.x, center.y + r), col, 1.6f);
        dl->AddLine(ImVec2(center.x - r, center.y), ImVec2(center.x + r, center.y), col, 1.6f);
        break;
      case SecIcon::model: // cube
        dl->AddRect(ImVec2(center.x - r * 0.8f, center.y - r * 0.8f),
                    ImVec2(center.x + r * 0.8f, center.y + r * 0.8f), col, 2.0f, 0, 1.6f);
        dl->AddLine(ImVec2(center.x - r * 0.8f, center.y), ImVec2(center.x + r * 0.8f, center.y), col, 1.2f);
        break;
      case SecIcon::image: // framed picture
        dl->AddRect(ImVec2(center.x - r, center.y - r * 0.8f),
                    ImVec2(center.x + r, center.y + r * 0.8f), col, 2.0f, 0, 1.6f);
        dl->AddCircleFilled(ImVec2(center.x - r * 0.4f, center.y - r * 0.2f), 1.6f, col);
        break;
      case SecIcon::rigid: // lightning / activity pulse
      {
        const ImVec2 pts[] = {
          { center.x - r, center.y }, { center.x - r * 0.3f, center.y },
          { center.x, center.y - r }, { center.x + r * 0.3f, center.y + r },
          { center.x + r * 0.6f, center.y }, { center.x + r, center.y }
        };
        dl->AddPolyline(pts, 6, col, 0, 1.6f);
        break;
      }
      case SecIcon::collider: // dashed sphere (approximated with a thin circle)
        dl->AddCircle(center, r * 0.9f, col, 0, 1.4f);
        break;
      case SecIcon::rotate: // circular arrow
        dl->PathArcTo(center, r * 0.85f, -1.4f, 3.6f, 16);
        dl->PathStroke(col, 0, 1.6f);
        dl->AddTriangleFilled(ImVec2(center.x + r * 0.85f, center.y - r * 0.5f),
                              ImVec2(center.x + r * 0.4f, center.y - r * 0.7f),
                              ImVec2(center.x + r * 1.05f, center.y - r * 0.05f), col);
        break;
      case SecIcon::scale: // diagonal with corner squares
        dl->AddLine(ImVec2(center.x - r * 0.7f, center.y + r * 0.7f),
                    ImVec2(center.x + r * 0.7f, center.y - r * 0.7f), col, 1.6f);
        dl->AddRectFilled(ImVec2(center.x - r * 0.9f, center.y + r * 0.45f),
                          ImVec2(center.x - r * 0.45f, center.y + r * 0.9f), col, 1.0f);
        dl->AddRect(ImVec2(center.x + r * 0.45f, center.y - r * 0.9f),
                    ImVec2(center.x + r * 0.9f, center.y - r * 0.45f), col, 1.0f, 0, 1.4f);
        break;
      case SecIcon::script: // document with code marks
      {
        dl->AddRect(ImVec2(center.x - r * 0.65f, center.y - r), ImVec2(center.x + r * 0.65f, center.y + r),
                    col, 2.0f, 0, 1.5f);
        dl->AddLine(ImVec2(center.x - r * 0.25f, center.y - r * 0.1f),
                    ImVec2(center.x - r * 0.45f, center.y + r * 0.15f), col, 1.3f);
        dl->AddLine(ImVec2(center.x - r * 0.45f, center.y + r * 0.15f),
                    ImVec2(center.x - r * 0.25f, center.y + r * 0.4f), col, 1.3f);
        dl->AddLine(ImVec2(center.x + r * 0.25f, center.y - r * 0.1f),
                    ImVec2(center.x + r * 0.45f, center.y + r * 0.15f), col, 1.3f);
        dl->AddLine(ImVec2(center.x + r * 0.45f, center.y + r * 0.15f),
                    ImVec2(center.x + r * 0.25f, center.y + r * 0.4f), col, 1.3f);
        break;
      }
      case SecIcon::scene: // stacked layers
        dl->AddQuad(ImVec2(center.x, center.y - r), ImVec2(center.x + r, center.y - r * 0.45f),
                    ImVec2(center.x, center.y + r * 0.1f), ImVec2(center.x - r, center.y - r * 0.45f),
                    col, 1.4f);
        dl->AddLine(ImVec2(center.x - r, center.y + r * 0.1f), ImVec2(center.x, center.y + r * 0.65f), col, 1.3f);
        dl->AddLine(ImVec2(center.x + r, center.y + r * 0.1f), ImVec2(center.x, center.y + r * 0.65f), col, 1.3f);
        break;
      case SecIcon::folder:
        dl->AddRect(ImVec2(center.x - r, center.y - r * 0.5f), ImVec2(center.x + r, center.y + r * 0.7f),
                    col, 1.5f, 0, 1.4f);
        dl->AddLine(ImVec2(center.x - r, center.y - r * 0.5f), ImVec2(center.x - r * 0.2f, center.y - r * 0.5f),
                    col, 1.4f);
        break;
      case SecIcon::plus:
        dl->AddLine(ImVec2(center.x, center.y - r), ImVec2(center.x, center.y + r), col, 1.8f);
        dl->AddLine(ImVec2(center.x - r, center.y), ImVec2(center.x + r, center.y), col, 1.8f);
        break;
      case SecIcon::minus:
        dl->AddLine(ImVec2(center.x - r, center.y), ImVec2(center.x + r, center.y), col, 1.8f);
        break;
      case SecIcon::light: // sun
        dl->AddCircle(center, r * 0.45f, col, 12, 1.5f);
        for (int i = 0; i < 8; ++i)
        {
          const float a = i * 3.14159265f / 4.0f;
          dl->AddLine(ImVec2(center.x + cosf(a) * r * 0.7f, center.y + sinf(a) * r * 0.7f),
                      ImVec2(center.x + cosf(a) * r, center.y + sinf(a) * r), col, 1.3f);
        }
        break;
      case SecIcon::block: // rounded square
        dl->AddRect(ImVec2(center.x - r * 0.85f, center.y - r * 0.85f),
                    ImVec2(center.x + r * 0.85f, center.y + r * 0.85f), col, 3.0f, 0, 1.6f);
        break;
      case SecIcon::rigidblock: // two offset squares
        dl->AddRect(ImVec2(center.x - r, center.y - r), ImVec2(center.x + r * 0.3f, center.y + r * 0.3f),
                    col, 2.0f, 0, 1.5f);
        dl->AddRect(ImVec2(center.x - r * 0.3f, center.y - r * 0.3f), ImVec2(center.x + r, center.y + r),
                    col, 2.0f, 0, 1.5f);
        break;
      case SecIcon::sphere:
        dl->AddCircle(center, r * 0.9f, col, 16, 1.6f);
        dl->PathArcTo(ImVec2(center.x - r * 0.2f, center.y - r * 0.3f), r * 0.7f, 0.1f, 1.3f, 8);
        dl->PathStroke(col, 0, 1.2f);
        break;
      case SecIcon::player: // head + shoulders
        dl->AddCircle(ImVec2(center.x, center.y - r * 0.4f), r * 0.4f, col, 12, 1.5f);
        dl->PathArcTo(ImVec2(center.x, center.y + r), r * 0.75f, 3.34f, 6.08f, 12);
        dl->PathStroke(col, 0, 1.5f);
        break;
      case SecIcon::play: // filled triangle
        dl->AddTriangleFilled(ImVec2(center.x - r * 0.7f, center.y - r), ImVec2(center.x - r * 0.7f, center.y + r),
                              ImVec2(center.x + r, center.y), col);
        break;
      case SecIcon::pause: // two filled bars
        dl->AddRectFilled(ImVec2(center.x - r * 0.8f, center.y - r), ImVec2(center.x - r * 0.15f, center.y + r),
                          col, 1.5f);
        dl->AddRectFilled(ImVec2(center.x + r * 0.15f, center.y - r), ImVec2(center.x + r * 0.8f, center.y + r),
                          col, 1.5f);
        break;
      case SecIcon::stop: // filled rounded square
        dl->AddRectFilled(ImVec2(center.x - r * 0.85f, center.y - r * 0.85f),
                          ImVec2(center.x + r * 0.85f, center.y + r * 0.85f), col, 2.0f);
        break;
      case SecIcon::speaker: // loudspeaker with a sound wave
        dl->AddRectFilled(ImVec2(center.x - r, center.y - r * 0.35f), ImVec2(center.x - r * 0.45f, center.y + r * 0.35f),
                          col, 1.0f);
        dl->AddQuadFilled(ImVec2(center.x - r * 0.45f, center.y - r * 0.35f), ImVec2(center.x + r * 0.15f, center.y - r),
                          ImVec2(center.x + r * 0.15f, center.y + r), ImVec2(center.x - r * 0.45f, center.y + r * 0.35f),
                          col);
        dl->PathArcTo(ImVec2(center.x + r * 0.15f, center.y), r * 0.75f, -0.8f, 0.8f, 10);
        dl->PathStroke(col, 0, 1.5f);
        break;
      case SecIcon::search: // magnifying glass
      {
        const float ringR = r * 0.62f;
        const ImVec2 ringC(center.x - r * 0.18f, center.y - r * 0.18f);
        dl->AddCircle(ringC, ringR, col, 12, 1.5f);
        const float d = ringR * 0.70f;
        dl->AddLine(ImVec2(ringC.x + d, ringC.y + d), ImVec2(center.x + r * 0.85f, center.y + r * 0.85f),
                    col, 1.6f);
        break;
      }
      case SecIcon::pan: // 4-way arrows
      {
        dl->AddLine(ImVec2(center.x, center.y - r), ImVec2(center.x, center.y + r), col, 1.5f);
        dl->AddLine(ImVec2(center.x - r, center.y), ImVec2(center.x + r, center.y), col, 1.5f);
        const float a = r * 0.4f;
        dl->AddTriangleFilled(ImVec2(center.x, center.y - r), ImVec2(center.x - a * 0.6f, center.y - r + a),
                              ImVec2(center.x + a * 0.6f, center.y - r + a), col);
        dl->AddTriangleFilled(ImVec2(center.x, center.y + r), ImVec2(center.x - a * 0.6f, center.y + r - a),
                              ImVec2(center.x + a * 0.6f, center.y + r - a), col);
        dl->AddTriangleFilled(ImVec2(center.x - r, center.y), ImVec2(center.x - r + a, center.y - a * 0.6f),
                              ImVec2(center.x - r + a, center.y + a * 0.6f), col);
        dl->AddTriangleFilled(ImVec2(center.x + r, center.y), ImVec2(center.x + r - a, center.y - a * 0.6f),
                              ImVec2(center.x + r - a, center.y + a * 0.6f), col);
        break;
      }
      case SecIcon::bone: // chain of three joints
      {
        const ImVec2 root(center.x - r * 0.7f, center.y + r * 0.7f);
        const ImVec2 middle(center.x - r * 0.05f, center.y - r * 0.15f);
        const ImVec2 tip(center.x + r * 0.7f, center.y - r * 0.7f);
        dl->AddLine(root, middle, col, 1.5f);
        dl->AddLine(middle, tip, col, 1.5f);
        dl->AddCircleFilled(root, r * 0.28f, col, 10);
        dl->AddCircleFilled(middle, r * 0.28f, col, 10);
        dl->AddCircleFilled(tip, r * 0.28f, col, 10);
        break;
      }
      case SecIcon::filmStrip: // frame with sprocket holes
        dl->AddRect(ImVec2(center.x - r, center.y - r * 0.8f), ImVec2(center.x + r, center.y + r * 0.8f),
                    col, 2.0f, 0, 1.4f);
        dl->AddLine(ImVec2(center.x - r, center.y - r * 0.35f), ImVec2(center.x + r, center.y - r * 0.35f), col, 1.2f);
        dl->AddLine(ImVec2(center.x - r, center.y + r * 0.35f), ImVec2(center.x + r, center.y + r * 0.35f), col, 1.2f);
        for (int i = -1; i <= 1; ++i)
        {
          const float x = center.x + static_cast<float>(i) * r * 0.5f;
          dl->AddLine(ImVec2(x, center.y - r * 0.8f), ImVec2(x, center.y - r * 0.35f), col, 1.2f);
          dl->AddLine(ImVec2(x, center.y + r * 0.35f), ImVec2(x, center.y + r * 0.8f), col, 1.2f);
        }
        break;
      default:
        break;
    }
  }

  // Computes the drawn width of an iconPill for right-alignment before drawing it.
  inline float iconPillWidth(const char* text)
  {
    return 8.0f + 14.0f + 7.0f + ImGui::CalcTextSize(text).x + 10.0f;
  }

  // A rounded pill with a leading icon + text (the inspector's selected-object type chip). Pure
  // decoration; advances the cursor past it.
  inline void iconPill(const SecIcon icon, const char* text, const ImVec4& iconCol = theme::accent,
                       const ImVec4& textCol = theme::t2, const ImVec4& bgCol = theme::inset)
  {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 ts = ImGui::CalcTextSize(text);
    constexpr float iconSize = 14.0f, padL = 8.0f, padR = 10.0f, gap = 7.0f, padY = 3.0f;
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float w = padL + iconSize + gap + ts.x + padR;
    const float h = ts.y + padY * 2.0f;

    dl->AddRectFilled(pos, ImVec2(pos.x + w, pos.y + h), u32Dimmed(bgCol), h * 0.5f);
    drawSecIcon(dl, ImVec2(pos.x + padL + iconSize * 0.5f, pos.y + h * 0.5f), iconSize, icon,
                u32Dimmed(iconCol));
    dl->AddText(ImVec2(pos.x + padL + iconSize + gap, pos.y + padY), u32Dimmed(textCol), text);

    ImGui::Dummy(ImVec2(w, h));
  }

  // A full-width inline list row with a leading accent icon + label (e.g. the inspector's inline
  // "Add Component" list). Fills with an accent wash on hover. Returns true when clicked. selected keeps
  // the wash on, in the stronger of the two accents, for a row that is a persistent choice rather than a
  // one-shot action (the settings nav).
  inline bool menuRow(const char* label, const SecIcon icon = SecIcon::none, const float height = 34.0f,
                      const bool selected = false)
  {
    const float w = ImGui::GetContentRegionAvail().x;
    const ImVec2 pos = ImGui::GetCursorScreenPos();

    ImGui::PushID(label);
    const bool clicked = ImGui::InvisibleButton("##row", ImVec2(w, height));
    const bool hovered = ImGui::IsItemHovered();
    ImGui::PopID();

    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (hovered || selected)
    {
      // A selected row reads stronger than a hovered one, so hovering the row next to the selected one
      // does not light them identically.
      dl->AddRectFilled(pos, ImVec2(pos.x + w, pos.y + height),
                        u32Dimmed(selected ? theme::accSoft : theme::accdim), 6.0f);
    }

    float textX = pos.x + 11.0f;
    if (icon != SecIcon::none)
    {
      drawSecIcon(dl, ImVec2(pos.x + 18.0f, pos.y + height * 0.5f), 15.0f, icon,
                  u32Dimmed(hovered || selected ? theme::accent : theme::t2));
      textX = pos.x + 34.0f;
    }
    const ImVec2 ts = ImGui::CalcTextSize(label);
    dl->AddText(ImVec2(textX, pos.y + (height - ts.y) * 0.5f),
                u32Dimmed(selected ? theme::accent : theme::t1), label);

    return clicked;
  }

  // A full-width text field with an inset search glyph on the left and a placeholder hint (the asset
  // browser's "Search assets" box). The extra left frame padding clears the glyph. Returns true when
  // the text changed this frame.
  inline bool searchField(const char* id, char* buf, const size_t bufSize, const char* hint = "Search",
                          const float width = 0.0f)
  {
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float h = ImGui::GetFrameHeight();

    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(34.0f, ImGui::GetStyle().FramePadding.y));
    ImGui::SetNextItemWidth(width > 0.0f ? width : ImGui::GetContentRegionAvail().x);
    const bool changed = ImGui::InputTextWithHint(id, hint, buf, bufSize);
    ImGui::PopStyleVar();

    drawSecIcon(ImGui::GetWindowDrawList(), ImVec2(pos.x + 18.0f, pos.y + h * 0.5f), 14.0f,
                SecIcon::search, u32Dimmed(theme::t3));

    return changed;
  }

  // A 34x34 icon button for the floating viewport tool rail. Accent-filled when `active`, subtle wash on
  // hover. Returns true when clicked.
  inline bool overlayIconButton(const char* id, const SecIcon icon, const bool active)
  {
    const float s = 34.0f;
    const ImVec2 pos = ImGui::GetCursorScreenPos();

    ImGui::PushID(id);
    const bool clicked = ImGui::InvisibleButton("##b", ImVec2(s, s));
    const bool hovered = ImGui::IsItemHovered();
    ImGui::PopID();

    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (active)
    {
      dl->AddRectFilled(pos, ImVec2(pos.x + s, pos.y + s), u32Dimmed(theme::accent), 6.0f);
    }
    else if (hovered)
    {
      dl->AddRectFilled(pos, ImVec2(pos.x + s, pos.y + s), u32Dimmed(theme::overlayHover), 6.0f);
    }

    const ImU32 col = active ? u32Dimmed(theme::onAcc) : u32Dimmed(theme::overlayIcon);
    drawSecIcon(dl, ImVec2(pos.x + s * 0.5f, pos.y + s * 0.5f), 16.0f, icon, col);

    return clicked;
  }

  inline ImVec4 lightenToward(const ImVec4& c, const float amount)
  {
    return ImVec4(c.x + (1.0f - c.x) * amount, c.y + (1.0f - c.y) * amount, c.z + (1.0f - c.z) * amount, c.w);
  }

  // A fixed-size (frame height square) icon button for the Scene Status toolbar, filled with `fill` when
  // enabled. A disabled button gets a recessed well and a muted icon, since ImGui's disabled alpha alone
  // is too subtle to read at a glance.
  inline bool iconButton(const char* id, const SecIcon icon, const bool enabled, const ImVec4& fill)
  {
    const float s = ImGui::GetFrameHeight();
    const ImVec2 pos = ImGui::GetCursorScreenPos();

    ImGui::BeginDisabled(!enabled);

    ImGui::PushStyleColor(ImGuiCol_Button, enabled ? fill : theme::inset);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, enabled ? lightenToward(fill, 0.2f) : theme::inset);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, enabled ? lightenToward(fill, 0.1f) : theme::inset);
    const bool clicked = ImGui::Button(id, ImVec2(s, s));
    ImGui::PopStyleColor(3);

    drawSecIcon(ImGui::GetWindowDrawList(), ImVec2(pos.x + s * 0.5f, pos.y + s * 0.5f), s * 0.55f, icon,
                ImGui::GetColorU32(enabled ? theme::inset : theme::t3));

    ImGui::EndDisabled();

    return clicked;
  }

  // Truncates `text` with a trailing ellipsis so it fits within `maxWidth` at the current font.
  inline std::string ellipsize(const char* text, const float maxWidth)
  {
    if (ImGui::CalcTextSize(text).x <= maxWidth)
    {
      return text;
    }

    std::string s = text;
    while (!s.empty() && ImGui::CalcTextSize((s + "...").c_str()).x > maxWidth)
    {
      s.pop_back();
    }
    return s + "...";
  }

  constexpr float sectionHeaderHeight = 36.0f;
  constexpr float sectionHeaderButtonSize = 22.0f;
  constexpr float sectionHeaderEdge = 7.0f;

  // Points down when open, right when collapsed.
  inline void drawSectionChevron(ImDrawList* dl, const ImVec2& center, const bool open)
  {
    const ImU32 color = u32Dimmed(theme::t3);
    if (open)
    {
      dl->AddTriangleFilled(ImVec2(center.x - 4.0f, center.y - 2.5f), ImVec2(center.x + 4.0f, center.y - 2.5f),
                            ImVec2(center.x, center.y + 3.5f), color);
    }
    else
    {
      dl->AddTriangleFilled(ImVec2(center.x - 2.5f, center.y - 4.0f), ImVec2(center.x - 2.5f, center.y + 4.0f),
                            ImVec2(center.x + 3.5f, center.y), color);
    }
  }

  // The "-" button with its top left corner at `pos`. Returns true when pressed.
  inline bool sectionRemoveButton(ImDrawList* dl, const ImVec2& pos)
  {
    const float btn = sectionHeaderButtonSize;
    ImGui::SetCursorScreenPos(pos);
    const bool pressed = ImGui::InvisibleButton("##rm", ImVec2(btn, btn));
    const bool hovered = ImGui::IsItemHovered();
    if (hovered)
    {
      dl->AddRectFilled(pos, ImVec2(pos.x + btn, pos.y + btn), u32Dimmed(theme::accdim), 5.0f);
    }
    dl->AddLine(ImVec2(pos.x + 6.0f, pos.y + btn * 0.5f), ImVec2(pos.x + btn - 6.0f, pos.y + btn * 0.5f),
                u32Dimmed(hovered ? theme::danger : theme::t3), 1.8f);

    return pressed;
  }

  // A component section header matching the mockup: rounded `head` bar, a chevron that points down when
  // open / right when collapsed, an accent icon, the title, and an optional right-aligned "-" remove
  // button. Open state is persisted in ImGui's per-window storage keyed by `GetID(label)`, which folds in
  // whatever id scope the caller has pushed - callers must push a stable scope (not an address that can
  // be freed and reused) if the state should survive the underlying object being rebuilt. Callers keep
  // the same bool-returning shape as ImGui::CollapsingHeader. Sets `*removeClicked` when the "-" is
  // pressed. A title that would reach the button is cut short and shown whole in a tooltip.
  inline bool sectionHeader(const char* label, const bool removable, bool* removeClicked,
                            const SecIcon icon = SecIcon::none)
  {
    if (removeClicked)
    {
      *removeClicked = false;
    }

    ImGuiStorage* storage = ImGui::GetStateStorage();
    const ImGuiID stateId = ImGui::GetID(label);
    bool open = storage->GetBool(stateId, true);

    const float h = sectionHeaderHeight;
    const float width = ImGui::GetContentRegionAvail().x;
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    ImGui::PushID(label);

    // Full-width toggle button (the remove button overlaps it on the right).
    ImGui::SetNextItemAllowOverlap();
    if (ImGui::InvisibleButton("##hdr", ImVec2(width, h)))
    {
      open = !open;
      storage->SetBool(stateId, open);
    }
    const bool hovered = ImGui::IsItemHovered();

    dl->AddRectFilled(pos, ImVec2(pos.x + width, pos.y + h),
                      u32Dimmed(hovered ? theme::hover : theme::head), 7.0f);
    dl->AddRect(pos, ImVec2(pos.x + width, pos.y + h), u32Dimmed(theme::line), 7.0f);

    drawSectionChevron(dl, ImVec2(pos.x + 18.0f, pos.y + h * 0.5f), open);

    // Accent icon + title.
    float textX = pos.x + 34.0f;
    if (icon != SecIcon::none)
    {
      drawSecIcon(dl, ImVec2(pos.x + 40.0f, pos.y + h * 0.5f), 14.0f, icon, u32Dimmed(theme::accent));
      textX = pos.x + 54.0f;
    }
    const float buttonWidth = removable ? sectionHeaderButtonSize + sectionHeaderEdge : 0.0f;
    const std::string shown = ellipsize(label, pos.x + width - buttonWidth - sectionHeaderEdge - textX);
    dl->AddText(ImVec2(textX, pos.y + (h - ImGui::CalcTextSize(label).y) * 0.5f), u32Dimmed(theme::t1),
                shown.c_str());
    if (hovered && shown != label)
    {
      ImGui::SetTooltip("%s", label);
    }

    if (removable)
    {
      const ImVec2 buttonPos(pos.x + width - buttonWidth, pos.y + (h - sectionHeaderButtonSize) * 0.5f);
      if (sectionRemoveButton(dl, buttonPos) && removeClicked)
      {
        *removeClicked = true;
      }
    }

    ImGui::PopID();

    // Advance the cursor past the header and add a little breathing room before the body.
    ImGui::SetCursorScreenPos(ImVec2(pos.x, pos.y + h));
    ImGui::Dummy(ImVec2(0.0f, 4.0f));

    return open;
  }

  // A labelled single-value drag field: muted label in the left column, framed value box filling the
  // rest of the row (the mockup's Gravity / Radius rows). Returns true if edited. `mixed` marks the
  // underlying stock DragFloat as ImGuiItemFlags_MixedValue, so ImGui shows "-" instead of the primary
  // object's value.
  inline bool labeledDrag(const char* label, float* v, const float speed = 0.1f, const bool mixed = false)
  {
    rowLabel(label);

    const float previous = *v;
    ImGui::PushID(label);
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
    ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, mixed);
    const bool edited = ImGui::DragFloat("##v", v, speed) && acceptFinite(label, v, previous);
    ImGui::PopItemFlag();
    ImGui::PopID();

    return edited;
  }

  // Draws a slider's label and leaves the cursor where its track starts.
  inline void sliderRowLabel(const char* label, const float valueColumnWidth)
  {
    const float rowStart = ImGui::GetCursorScreenPos().x;
    const SliderRowPlan plan = sliderRowPlan(ImGui::GetContentRegionAvail().x, ImGui::CalcTextSize(label).x,
                                             rowLabelColumn(label) - ImGui::GetCursorPosX(), valueColumnWidth);

    if (plan.labelOnOwnLine)
    {
      textWrappedColored(theme::t2, label);
      return;
    }

    rowLabel(label);
    ImGui::SetCursorScreenPos(ImVec2(rowStart + plan.trackOffset, ImGui::GetCursorScreenPos().y));
  }

  // An accent track slider with a glowing thumb (Friction / Mass / Scale All in the mockup).
  // Label sits in the left column, or on its own line when the track would get too short; the value sits
  // right-aligned in a fixed-width column after the track, in the primary text color, so every slider's track
  // ends at the same x. `mixed` (the selected objects disagree on this field) draws an empty track with a neutral
  // thumb and "-" instead of a fill/thumb position derived from `*v`, which would otherwise misrepresent it as the
  // settled value - this widget is hand-drawn rather than a stock ImGui slider, so it has no
  // ImGuiItemFlags_MixedValue to lean on and renders its own mixed state instead. Dragging still sets a concrete
  // value for the whole selection, same as any other edit here.
  inline bool accentSlider(const char* label, float* v, const float min, const float max,
                           const bool mixed = false, const ImGuiSliderFlags flags = ImGuiSliderFlags_None)
  {
    const SliderScale scale = (flags & ImGuiSliderFlags_Logarithmic) != 0 ? SliderScale::logarithmic
                                                                          : SliderScale::linear;
    const float valueColumnWidth = ImGui::CalcTextSize("-1000.000").x;
    sliderRowLabel(label, valueColumnWidth);

    const float width = ImGui::GetContentRegionAvail().x;
    const float h = 28.0f;
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const SliderLayout layout = sliderLayout(pos.x, width, valueColumnWidth);

    ImGui::PushID(label);
    ImGui::InvisibleButton("##slider", ImVec2(std::max(1.0f, layout.trackLength()), h));
    const bool active = ImGui::IsItemActive();
    const bool pressed = ImGui::IsItemActivated();
    ImGui::PopID();

    bool edited = false;
    if (active)
    {
      const float nv = sliderValueAt(ImGui::GetIO().MousePos.x, layout, min, max, scale);
      // A press on a mixed slider picks a value even when it is the one `v` already holds.
      if (nv != *v || (mixed && pressed))
      {
        const float previous = *v;
        *v = nv;
        edited = acceptFinite(label, v, previous);
      }
    }

    const float cy = pos.y + h * 0.5f;
    const float trackH = 6.0f;
    const float trackTop = cy - trackH * 0.5f;
    const float trackBottom = cy + trackH * 0.5f;
    ImDrawList* dl = ImGui::GetWindowDrawList();

    // Track (background).
    dl->AddRectFilled(ImVec2(layout.trackStart, trackTop), ImVec2(layout.trackEnd, trackBottom),
                      u32Dimmed(theme::inset), trackH * 0.5f);
    dl->AddRect(ImVec2(layout.trackStart, trackTop), ImVec2(layout.trackEnd, trackBottom),
                u32Dimmed(theme::line), trackH * 0.5f);

    char buf[32];
    if (mixed)
    {
      // A centered, neutral thumb - not at any particular fraction of [min, max], since there is no one
      // value to place it at - and "-" where the number would read.
      const ImVec2 center((layout.trackStart + layout.trackEnd) * 0.5f, cy);
      dl->AddCircleFilled(center, 9.0f, u32Dimmed(theme::line2));
      dl->AddCircleFilled(center, 7.0f, u32Dimmed(theme::inset));

      std::snprintf(buf, sizeof(buf), "-");
    }
    else
    {
      const float t = sliderFraction(*v, min, max, scale);
      const float fillX = layout.trackStart + layout.trackLength() * t;
      dl->AddRectFilled(ImVec2(layout.trackStart, trackTop), ImVec2(fillX, trackBottom),
                        u32Dimmed(theme::accent), trackH * 0.5f);

      // Thumb with accent glow ring.
      dl->AddCircleFilled(ImVec2(fillX, cy), 9.0f, u32Dimmed(theme::accdim));
      dl->AddCircleFilled(ImVec2(fillX, cy), 7.0f, u32Dimmed(theme::accent));

      std::snprintf(buf, sizeof(buf), "%.3f", *v);
    }

    const ImVec2 vts = ImGui::CalcTextSize(buf);
    dl->PushClipRect(ImVec2(layout.trackEnd + sliderValueGap, pos.y), ImVec2(layout.valueRight, pos.y + h), true);
    dl->AddText(ImVec2(layout.valueRight - vts.x, cy - vts.y * 0.5f), u32Dimmed(theme::t1), buf);
    dl->PopClipRect();

    return edited;
  }

  // ------------------------------------------------------------------------------------------------
  // Asset widgets (asset grid card + model-renderer reference row)
  // ------------------------------------------------------------------------------------------------

  // The part of a texture a thumbnail shows, and its width over height.
  struct ThumbRegion
  {
    ImVec2 uv0 = ImVec2(0, 0);
    ImVec2 uv1 = ImVec2(1, 1);
    float aspect = 1.0f;
  };

  // Draws a thumbnail into the square [p0,p1]: the region of the texture centered at its aspect when
  // `thumb != 0`, otherwise a centered type icon on a faint tinted backdrop.
  inline void drawThumb(ImDrawList* dl, const ImVec2& p0, const ImVec2& p1, const ImTextureID thumb,
                        const SecIcon icon, const ImVec4& iconCol, const float rounding,
                        const ThumbRegion& region = {})
  {
    if (thumb != 0)
    {
      const float insetX = (p1.x - p0.x) * 0.5f * (1.0f - std::min(region.aspect, 1.0f));
      const float insetY = (p1.y - p0.y) * 0.5f * (1.0f - std::min(1.0f / region.aspect, 1.0f));
      dl->AddImageRounded(thumb, ImVec2(p0.x + insetX, p0.y + insetY), ImVec2(p1.x - insetX, p1.y - insetY),
                          region.uv0, region.uv1, u32Dimmed(ImVec4(1.0f, 1.0f, 1.0f, 1.0f)), rounding);
      return;
    }

    ImVec4 tint = iconCol;
    tint.w = 0.14f;
    dl->AddRectFilled(p0, p1, u32Dimmed(tint), rounding);
    const ImVec2 center((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f);
    drawSecIcon(dl, center, (p1.y - p0.y) * 0.42f, icon, u32Dimmed(iconCol));
  }

  // A square asset grid tile (thumbnail/icon + type badge). Submits an InvisibleButton as the tile, so
  // the caller can attach drag-drop / double-click handling to the last item immediately after. Returns
  // true when clicked. Draw the filename underneath with assetCardLabel().
  inline bool assetCard(const float size, const ImTextureID thumb, const SecIcon icon,
                        const ImVec4& iconCol, const char* kind, const ImVec4& kindCol,
                        const bool selected = false, const ThumbRegion& region = {})
  {
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const bool clicked = ImGui::InvisibleButton("##tile", ImVec2(size, size));
    const bool hovered = ImGui::IsItemHovered();

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p1(pos.x + size, pos.y + size);

    dl->AddRectFilled(pos, p1, u32Dimmed(theme::inset), 8.0f);
    drawThumb(dl, pos, p1, thumb, icon, iconCol, 8.0f, region);
    // Selected tiles get a solid 2px accent ring; otherwise hover tints the border and the rest sit on
    // the faint line color.
    if (selected)
    {
      dl->AddRect(pos, p1, u32Dimmed(theme::accent), 8.0f, 0, 2.0f);
    }
    else
    {
      dl->AddRect(pos, p1, u32Dimmed(hovered ? theme::accent : theme::line), 8.0f);
    }

    // Type badge (color dot + kind) top-left.
    const ImVec2 ts = ImGui::CalcTextSize(kind);
    const float dot = 7.0f, padL = 6.0f, gap = 5.0f, padR = 8.0f, bh = ts.y + 4.0f;
    const ImVec2 b0(pos.x + 7.0f, pos.y + 7.0f);
    const ImVec2 b1(b0.x + padL + dot + gap + ts.x + padR, b0.y + bh);
    dl->AddRectFilled(b0, b1, u32Dimmed(theme::cardBadgeBg), bh * 0.5f);
    dl->AddCircleFilled(ImVec2(b0.x + padL + dot * 0.5f, (b0.y + b1.y) * 0.5f), dot * 0.5f, u32Dimmed(kindCol));
    dl->AddText(ImVec2(b0.x + padL + dot + gap, b0.y + 2.0f), u32Dimmed(theme::cardBadgeText), kind);

    return clicked;
  }

  // The filename label drawn under an assetCard, ellipsized to the tile width. Sits directly under the
  // tile on the standard item gap (the mockup's ~9px thumbnail-to-name spacing).
  inline void assetCardLabel(const char* name, const float width)
  {
    ImGui::TextColored(theme::t1, "%s", ellipsize(name, width).c_str());
    ImGui::Spacing();
  }

  // A full-width model-renderer reference slot (mockup: 30px thumb + kind label + filename + folder
  // glyph). Submits an InvisibleButton spanning the row, so the caller can wrap it in a drag-drop
  // target. Returns true when clicked.
  inline bool assetRefRow(const char* id, const char* kind, const char* name, const ImTextureID thumb,
                          const SecIcon icon, const ImVec4& iconCol, const ThumbRegion& region = {})
  {
    const float h = 58.0f;
    const float w = ImGui::GetContentRegionAvail().x;
    const ImVec2 pos = ImGui::GetCursorScreenPos();

    ImGui::PushID(id);
    const bool clicked = ImGui::InvisibleButton("##row", ImVec2(w, h));
    const bool hovered = ImGui::IsItemHovered();
    ImGui::PopID();

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p1(pos.x + w, pos.y + h);
    dl->AddRectFilled(pos, p1, u32Dimmed(theme::inset), 7.0f);
    dl->AddRect(pos, p1, u32Dimmed(hovered ? theme::line2 : theme::line), 7.0f);

    // Thumbnail box.
    const float tb = 42.0f, pad = 9.0f;
    const ImVec2 t0(pos.x + pad, pos.y + (h - tb) * 0.5f);
    const ImVec2 t1(t0.x + tb, t0.y + tb);
    drawThumb(dl, t0, t1, thumb, icon, iconCol, 5.0f, region);

    // Folder glyph on the right.
    const float folderR = 8.0f;
    const ImVec2 fc(p1.x - pad - folderR, pos.y + h * 0.5f);
    drawSecIcon(dl, fc, folderR * 2.0f, SecIcon::folder, u32Dimmed(theme::t3));

    // Kind (muted) over filename.
    const float tx = t1.x + 12.0f;
    const float nameMax = (fc.x - folderR - 8.0f) - tx;
    dl->AddText(ImVec2(tx, pos.y + 13.0f), u32Dimmed(theme::t3), kind);
    dl->AddText(ImVec2(tx, pos.y + 31.0f), u32Dimmed(theme::t1), ellipsize(name, nameMax).c_str());

    return clicked;
  }

  // The width accentCheckboxCompact lays out for a label: box, gap and text.
  [[nodiscard]] inline float accentCheckboxCompactWidth(const char* label)
  {
    return 17.0f + 8.0f + ImGui::CalcTextSize(label).x;
  }

  // A compact accent checkbox that sizes to its own content (box + label), so several can sit on one row
  // with SameLine (the asset browser's filter chips). Returns true when toggled. `mixed` draws and settles as
  // accentCheckbox's does.
  inline bool accentCheckboxCompact(const char* label, bool* v, const bool mixed = false)
  {
    const float box = 17.0f;
    const ImVec2 ts = ImGui::CalcTextSize(label);
    const float h = std::max(box, ImGui::GetFrameHeight());
    const float w = accentCheckboxCompactWidth(label);
    const ImVec2 pos = ImGui::GetCursorScreenPos();

    ImGui::PushID(label);
    const bool pressed = ImGui::InvisibleButton("##cb", ImVec2(w, h));
    ImGui::PopID();
    if (pressed)
    {
      *v = mixed ? true : !*v;
    }

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 boxMin(pos.x, pos.y + (h - box) * 0.5f);
    const ImVec2 boxMax(boxMin.x + box, boxMin.y + box);
    dl->AddRectFilled(boxMin, boxMax, u32Dimmed(!mixed && *v ? theme::accent : theme::inset), 5.0f);
    if (mixed)
    {
      dl->AddRect(boxMin, boxMax, u32Dimmed(theme::line2), 5.0f);
      dl->AddLine(ImVec2(boxMin.x + box * 0.24f, boxMin.y + box * 0.5f),
                  ImVec2(boxMax.x - box * 0.24f, boxMin.y + box * 0.5f), u32Dimmed(theme::accent), 2.2f);
    }
    else if (!*v)
    {
      dl->AddRect(boxMin, boxMax, u32Dimmed(theme::line2), 5.0f);
    }
    else
    {
      const ImU32 mark = u32Dimmed(theme::onAcc);
      dl->AddLine(ImVec2(boxMin.x + box * 0.26f, boxMin.y + box * 0.52f),
                  ImVec2(boxMin.x + box * 0.44f, boxMin.y + box * 0.70f), mark, 2.2f);
      dl->AddLine(ImVec2(boxMin.x + box * 0.44f, boxMin.y + box * 0.70f),
                  ImVec2(boxMin.x + box * 0.76f, boxMin.y + box * 0.32f), mark, 2.2f);
    }
    dl->AddText(ImVec2(boxMax.x + 8.0f, pos.y + (h - ts.y) * 0.5f), u32Dimmed(theme::t1), label);

    return pressed;
  }

  // ------------------------------------------------------------------------------------------------
  // Buttons + empty states
  // ------------------------------------------------------------------------------------------------

  // A small square icon button for inline row actions (+/- on object rows). Accent wash on hover,
  // or a red wash when `danger`. `h` defaults to `w` (square); pass the row's height so the hit/wash
  // area fills the full row instead of leaving dead space above/below. Returns true when clicked.
  inline bool rowIconButton(const char* id, const SecIcon icon, const bool danger, const float w = 27.0f,
                             const float h = -1.0f)
  {
    const float height = h > 0.0f ? h : w;
    const ImVec2 pos = ImGui::GetCursorScreenPos();

    ImGui::PushID(id);
    const bool clicked = ImGui::InvisibleButton("##b", ImVec2(w, height));
    const bool hovered = ImGui::IsItemHovered();
    ImGui::PopID();

    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (hovered)
    {
      dl->AddRectFilled(pos, ImVec2(pos.x + w, pos.y + height),
                        u32Dimmed(danger ? theme::v4(58, 35, 38) : theme::accdim), 5.0f);
    }
    const ImVec4 iconCol = hovered ? (danger ? theme::danger : theme::accent) : theme::t3;
    const float iconSize = (w < height ? w : height) * 0.48f;
    drawSecIcon(dl, ImVec2(pos.x + w * 0.5f, pos.y + height * 0.5f), iconSize, icon, u32Dimmed(iconCol));

    return clicked;
  }

  // Draws a dashed rounded-less rectangle border around [p0,p1].
  inline void drawDashedRect(ImDrawList* dl, const ImVec2& p0, const ImVec2& p1, const ImU32 col,
                             const float dash = 5.0f, const float gap = 4.0f, const float thickness = 1.0f)
  {
    const auto edge = [&](const ImVec2& a, const ImVec2& b) {
      const float dx = b.x - a.x, dy = b.y - a.y;
      const float len = std::sqrt(dx * dx + dy * dy);
      if (len <= 0.0f)
      {
        return;
      }
      const float ux = dx / len, uy = dy / len;
      for (float t = 0.0f; t < len; t += dash + gap)
      {
        const float e = std::min(t + dash, len);
        dl->AddLine(ImVec2(a.x + ux * t, a.y + uy * t), ImVec2(a.x + ux * e, a.y + uy * e), col, thickness);
      }
    };
    edge(p0, ImVec2(p1.x, p0.y));
    edge(ImVec2(p1.x, p0.y), p1);
    edge(p1, ImVec2(p0.x, p1.y));
    edge(ImVec2(p0.x, p1.y), p0);
  }

  // Centers an optional icon + label inside [pos, pos+size] in `col`.
  inline void drawCenteredIconLabel(ImDrawList* dl, const ImVec2& pos, const ImVec2& size,
                                    const SecIcon icon, const char* label, const ImU32 col)
  {
    const ImVec2 ts = ImGui::CalcTextSize(label);
    const float iconW = icon != SecIcon::none ? 22.0f : 0.0f;
    const float total = iconW + ts.x;
    float x = pos.x + (size.x - total) * 0.5f;
    const float cy = pos.y + size.y * 0.5f;
    if (icon != SecIcon::none)
    {
      drawSecIcon(dl, ImVec2(x + 8.0f, cy), 16.0f, icon, col);
      x += iconW;
    }
    dl->AddText(ImVec2(x, cy - ts.y * 0.5f), col, label);
  }

  // A full-width accent button (accent-dim fill + accent border/text, matching the mockup's "Create New
  // Object"). Returns true when clicked.
  inline bool accentButton(const char* label, const SecIcon icon = SecIcon::none, const float height = 40.0f)
  {
    const float w = ImGui::GetContentRegionAvail().x;
    const ImVec2 pos = ImGui::GetCursorScreenPos();

    const bool clicked = ImGui::InvisibleButton(label, ImVec2(w, height));
    const bool hovered = ImGui::IsItemHovered();

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p1(pos.x + w, pos.y + height);
    dl->AddRectFilled(pos, p1, u32Dimmed(hovered ? theme::accSoft : theme::accdim), 7.0f);
    dl->AddRect(pos, p1, u32Dimmed(theme::accSoft), 7.0f);
    drawCenteredIconLabel(dl, pos, ImVec2(w, height), icon, label, u32Dimmed(theme::accent));

    return clicked;
  }

  // A full-width dashed accent button (the mockup's "Add Component"). Returns true when clicked.
  inline bool dashedButton(const char* label, const SecIcon icon = SecIcon::none, const float height = 40.0f)
  {
    const float w = ImGui::GetContentRegionAvail().x;
    const ImVec2 pos = ImGui::GetCursorScreenPos();

    const bool clicked = ImGui::InvisibleButton(label, ImVec2(w, height));
    const bool hovered = ImGui::IsItemHovered();

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p1(pos.x + w, pos.y + height);
    dl->AddRectFilled(pos, p1, u32Dimmed(hovered ? theme::accdim : theme::v4(31, 184, 212, 22)), 7.0f);
    drawDashedRect(dl, pos, p1, u32Dimmed(theme::accSoft), 6.0f, 4.0f, 1.2f);
    drawCenteredIconLabel(dl, pos, ImVec2(w, height), icon, label, u32Dimmed(theme::accent));

    return clicked;
  }

  // A dashed empty-state box with centered muted text (the mockup's "No scripts attached"). The text wraps to
  // the available width and the box grows to fit it.
  inline void dashedBox(const char* text, const float minHeight = 60.0f)
  {
    constexpr float padding = 10.0f;
    const float w = ImGui::GetContentRegionAvail().x;
    const ImVec2 pos = ImGui::GetCursorScreenPos();

    const auto lines = wrapTextLines(text, std::max(1.0f, w - 2.0f * padding), [](const std::string_view s)
    {
      return ImGui::CalcTextSize(s.data(), s.data() + s.size()).x;
    });

    const float lineHeight = ImGui::GetTextLineHeight();
    const float height = dashedBoxHeight(lines.size(), lineHeight, padding, minHeight);
    ImGui::Dummy(ImVec2(w, height));

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p1(pos.x + w, pos.y + height);
    drawDashedRect(dl, pos, p1, u32Dimmed(theme::line2), 5.0f, 4.0f, 1.0f);

    float y = pos.y + (height - static_cast<float>(lines.size()) * lineHeight) * 0.5f;
    for (const auto& line : lines)
    {
      const ImVec2 ts = ImGui::CalcTextSize(line.c_str());
      dl->AddText(ImVec2(pos.x + (w - ts.x) * 0.5f, y), u32Dimmed(theme::t3), line.c_str());
      y += lineHeight;
    }
  }

  // A centered "all clear" empty state (the mockup's "No problems detected"): a green check inside a
  // tinted circle over muted text. Fills the available content region and centers the block within it.
  inline void successEmptyState(const char* text)
  {
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    constexpr float circleR = 23.0f;
    constexpr float gap = 12.0f;
    const ImVec2 ts = ImGui::CalcTextSize(text);
    const float blockH = circleR * 2.0f + gap + ts.y;

    const float cx = origin.x + avail.x * 0.5f;
    float y = origin.y + std::max(0.0f, (avail.y - blockH) * 0.5f);

    // Tinted circle + check mark.
    const ImVec2 cc(cx, y + circleR);
    ImVec4 tint = theme::sceneGreen;
    tint.w = 0.15f;
    dl->AddCircleFilled(cc, circleR, u32Dimmed(tint));
    const ImU32 mark = u32Dimmed(theme::sceneGreen);
    const float s = circleR;
    dl->AddLine(ImVec2(cc.x - s * 0.32f, cc.y + s * 0.02f), ImVec2(cc.x - s * 0.06f, cc.y + s * 0.28f), mark, 2.6f);
    dl->AddLine(ImVec2(cc.x - s * 0.06f, cc.y + s * 0.28f), ImVec2(cc.x + s * 0.36f, cc.y - s * 0.22f), mark, 2.6f);

    y += circleR * 2.0f + gap;
    dl->AddText(ImVec2(cx - ts.x * 0.5f, y), u32Dimmed(theme::t2), text);
  }

  // A centered neutral empty state: a muted icon in a subtle disc over a primary line and an optional
  // secondary line (e.g. the inspector's "No object selected"). Fills the available content region.
  inline void emptyState(const SecIcon icon, const char* text, const char* subtext = nullptr)
  {
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    constexpr float circleR = 24.0f;
    constexpr float gap = 13.0f;
    constexpr float subGap = 5.0f;
    const float wrapWidth = std::max(avail.x - 8.0f, 1.0f);
    const ImVec2 ts = ImGui::CalcTextSize(text, nullptr, false, wrapWidth);
    const ImVec2 ss = subtext ? ImGui::CalcTextSize(subtext, nullptr, false, wrapWidth) : ImVec2(0.0f, 0.0f);
    float blockH = circleR * 2.0f + gap + ts.y;
    if (subtext)
    {
      blockH += subGap + ss.y;
    }

    const float cx = origin.x + avail.x * 0.5f;
    float y = origin.y + std::max(0.0f, (avail.y - blockH) * 0.5f);

    const ImVec2 cc(cx, y + circleR);
    dl->AddCircleFilled(cc, circleR, u32Dimmed(theme::head));
    drawSecIcon(dl, cc, circleR * 0.9f, icon, u32Dimmed(theme::t3));

    ImFont* font = ImGui::GetFont();
    const float fontSize = ImGui::GetFontSize();

    y += circleR * 2.0f + gap;
    dl->AddText(font, fontSize, ImVec2(cx - ts.x * 0.5f, y), u32Dimmed(theme::t2), text, nullptr, wrapWidth);
    if (subtext)
    {
      y += ts.y + subGap;
      dl->AddText(font, fontSize, ImVec2(cx - ss.x * 0.5f, y), u32Dimmed(theme::t3), subtext, nullptr, wrapWidth);
    }
  }
}

#endif //ECS3D_GUICOMPONENTS_H
