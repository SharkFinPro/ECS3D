#include "ParticleGradientEditor.h"
#include "GuiComponents.h"
#include "ParticleCurveEdit.h"
#include <imgui.h>
#include <glm/glm.hpp>
#include <algorithm>
#include <cmath>

namespace {
  struct Strip {
    ImVec2 min;
    ImVec2 max;
    float pad = 0.0f;
    float stripHeight = 0.0f;

    [[nodiscard]] float xAt(const float t) const
    {
      return min.x + pad + t * (max.x - min.x - 2.0f * pad);
    }

    [[nodiscard]] float timeAt(const float x) const
    {
      return (x - min.x - pad) / std::max(1.0f, max.x - min.x - 2.0f * pad);
    }

    [[nodiscard]] float bandTop() const
    {
      return min.y + stripHeight;
    }
  };

  // HDR channels are shown clamped to 1. GetColorU32 applies the style alpha, so the strip dims when disabled.
  [[nodiscard]] ImU32 displayColor(const glm::vec4& color)
  {
    const glm::vec4 shown = glm::clamp(color, glm::vec4(0.0f), glm::vec4(1.0f));

    return ImGui::GetColorU32(ImVec4(shown.r, shown.g, shown.b, shown.a));
  }

  [[nodiscard]] ImU32 opaqueColor(const glm::vec4& color)
  {
    return displayColor(glm::vec4(color.r, color.g, color.b, 1.0f));
  }

  [[nodiscard]] std::optional<size_t> hitMarker(const Strip& strip, const std::vector<ParticleColorKey>& keys,
                                                const ImVec2& mouse, const float halfWidth)
  {
    if (mouse.y < strip.bandTop() || mouse.y > strip.max.y)
    {
      return std::nullopt;
    }

    std::optional<size_t> best;
    float bestDistance = halfWidth;

    for (size_t i = 0; i < keys.size(); ++i)
    {
      const float distance = std::abs(strip.xAt(keys[i].t) - mouse.x);
      if (distance <= bestDistance)
      {
        bestDistance = distance;
        best = i;
      }
    }

    return best;
  }

  void drawChecker(ImDrawList* dl, const Strip& strip)
  {
    const float x0 = strip.xAt(0.0f);
    const float x1 = strip.xAt(1.0f);
    const float cell = strip.stripHeight / 3.0f;
    const ImU32 light = gc::u32Dimmed(ImVec4(0.55f, 0.55f, 0.58f, 1.0f));
    const ImU32 dark = gc::u32Dimmed(ImVec4(0.32f, 0.32f, 0.35f, 1.0f));

    dl->PushClipRect(ImVec2(x0, strip.min.y), ImVec2(x1, strip.bandTop()), true);
    for (int row = 0; row < 3; ++row)
    {
      for (int column = 0; strip.min.x + strip.pad + static_cast<float>(column) * cell < x1; ++column)
      {
        const float x = x0 + static_cast<float>(column) * cell;
        const float y = strip.min.y + static_cast<float>(row) * cell;
        dl->AddRectFilled(ImVec2(x, y), ImVec2(x + cell, y + cell), (row + column) % 2 == 0 ? light : dark);
      }
    }
    dl->PopClipRect();
  }

  void drawGradient(ImDrawList* dl, const Strip& strip, const std::vector<ParticleColorKey>& keys)
  {
    std::vector<ParticleColorKey> stops = keys;
    if (stops.empty())
    {
      stops.push_back({0.0f, glm::vec4(1.0f)});
      stops.push_back({1.0f, glm::vec4(1.0f, 1.0f, 1.0f, 0.0f)});
    }
    else
    {
      if (stops.front().t > 0.0f)
      {
        stops.insert(stops.begin(), ParticleColorKey{0.0f, stops.front().color});
      }

      if (stops.back().t < 1.0f)
      {
        stops.push_back(ParticleColorKey{1.0f, stops.back().color});
      }
    }

    const float top = strip.min.y;
    const float bottom = strip.bandTop();
    for (size_t i = 0; i + 1 < stops.size(); ++i)
    {
      if (stops[i + 1].t <= stops[i].t)
      {
        continue;
      }

      const ImU32 left = displayColor(stops[i].color);
      const ImU32 right = displayColor(stops[i + 1].color);
      dl->AddRectFilledMultiColor(ImVec2(strip.xAt(stops[i].t), top), ImVec2(strip.xAt(stops[i + 1].t), bottom),
                                  left, right, right, left);
    }
  }

  void drawMarkers(ImDrawList* dl, const Strip& strip, const std::vector<ParticleColorKey>& keys,
                   const std::optional<size_t>& selected, const float half)
  {
    const float top = strip.bandTop() + 2.0f;
    const float bottom = strip.max.y - 1.0f;

    for (size_t i = 0; i < keys.size(); ++i)
    {
      const float x = strip.xAt(keys[i].t);
      const ImVec2 a(x - half, top);
      const ImVec2 b(x + half, bottom);
      const bool isSelected = selected && *selected == i;

      dl->AddRectFilled(a, b, opaqueColor(keys[i].color), 2.0f);
      dl->AddRect(a, b, gc::u32Dimmed(isSelected ? theme::accent : theme::line2), 2.0f, 0, isSelected ? 2.0f : 1.0f);
    }
  }
}

bool ParticleGradientEditor::display(const char* label, std::vector<ParticleColorKey>& keys)
{
  using namespace particleCurveEdit;

  bool changed = false;

  if (m_selected && *m_selected >= keys.size())
  {
    m_selected.reset();
  }

  ImGui::PushID(label);
  ImGui::AlignTextToFramePadding();
  ImGui::TextColored(theme::t2, "%s", label);

  const float fontSize = ImGui::GetFontSize();
  const float stripHeight = fontSize * 1.8f;
  const float bandHeight = fontSize * 0.9f;
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  const ImVec2 size(std::max(1.0f, ImGui::GetContentRegionAvail().x), stripHeight + bandHeight);

  ImGui::InvisibleButton("##strip", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);

  const float half = fontSize * 0.35f;
  const Strip strip{origin, ImVec2(origin.x + size.x, origin.y + size.y), half + 1.0f, stripHeight};
  const ImVec2 mouse = ImGui::GetIO().MousePos;

  if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
  {
    if (const auto hit = hitMarker(strip, keys, mouse, half + 2.0f))
    {
      m_selected = hit;
      m_dragging = true;
      m_dragMouseX = mouse.x;
      m_dragTime = keys[*hit].t;
    }
    else if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
    {
      if (const auto added = addKeyAt(keys, strip.timeAt(mouse.x)))
      {
        m_selected = added;
        m_dragging = true;
        m_dragMouseX = mouse.x;
        m_dragTime = keys[*added].t;
        changed = true;
      }
    }
    else
    {
      m_selected.reset();
    }
  }
  else if (ImGui::IsItemClicked(ImGuiMouseButton_Right))
  {
    const auto hit = hitMarker(strip, keys, mouse, half + 2.0f);
    if (hit && removeKey(keys, *hit))
    {
      if (m_selected && *m_selected == *hit)
      {
        m_selected.reset();
      }
      else if (m_selected && *m_selected > *hit)
      {
        --*m_selected;
      }

      m_dragging = false;
      changed = true;
    }
  }

  if (m_dragging && (!ImGui::IsItemActive() || !ImGui::IsMouseDown(ImGuiMouseButton_Left) || !m_selected))
  {
    m_dragging = false;
  }

  if (m_dragging)
  {
    const float t = clampTime(m_dragTime + strip.timeAt(mouse.x) - strip.timeAt(m_dragMouseX));
    if (t != keys[*m_selected].t)
    {
      m_selected = moveKey(keys, *m_selected, t);
      changed = true;
    }
  }

  const bool hovered = ImGui::IsItemHovered();

  ImDrawList* dl = ImGui::GetWindowDrawList();
  drawChecker(dl, strip);
  drawGradient(dl, strip, keys);
  dl->AddRect(ImVec2(strip.xAt(0.0f), strip.min.y), ImVec2(strip.xAt(1.0f), strip.bandTop()),
              gc::u32Dimmed(theme::line2));
  drawMarkers(dl, strip, keys, m_selected, half);

  if (hovered && !m_dragging)
  {
    ImGui::SetTooltip("Double-click to add a key, drag to move, right-click to remove");
  }

  if (m_selected)
  {
    float time = keys[*m_selected].t;
    if (gc::labeledDrag("Time", &time, 0.005f) && clampTime(time) != keys[*m_selected].t)
    {
      m_selected = moveKey(keys, *m_selected, time);
      changed = true;
    }

    gc::rowLabel("Color");
    glm::vec4 color = keys[*m_selected].color;
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
    if (ImGui::ColorEdit4("##color", &color.x,
                          ImGuiColorEditFlags_Float | ImGuiColorEditFlags_HDR | ImGuiColorEditFlags_AlphaBar))
    {
      keys[*m_selected].color = color;
      clampKey(keys[*m_selected]);
      changed = true;
    }

    if (ImGui::Button("Remove Key"))
    {
      removeKey(keys, *m_selected);
      m_selected.reset();
      changed = true;
    }

    ImGui::SameLine();
  }

  ImGui::BeginDisabled(keys.empty());
  if (ImGui::Button("Reset"))
  {
    keys.clear();
    m_selected.reset();
    changed = true;
  }
  ImGui::EndDisabled();

  ImGui::PopID();

  return changed;
}

void ParticleGradientEditor::clearSelection()
{
  m_selected.reset();
  m_dragging = false;
}
