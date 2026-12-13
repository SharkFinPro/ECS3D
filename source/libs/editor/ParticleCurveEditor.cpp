#include "ParticleCurveEditor.h"
#include "GuiComponents.h"
#include "ParticleCurveEdit.h"
#include <imgui.h>
#include <algorithm>
#include <array>
#include <cstdio>

namespace {
  constexpr std::array<float, 6> niceTops = {2.0f, 5.0f, 10.0f, 20.0f, 50.0f, 100.0f};

  [[nodiscard]] float niceTop(const std::vector<ParticleCurveKey>& keys)
  {
    float highest = 0.0f;
    for (const auto& key : keys)
    {
      highest = std::max(highest, key.value);
    }

    const float wanted = std::max(2.0f, highest * 1.25f);
    for (const float top : niceTops)
    {
      if (wanted <= top)
      {
        return top;
      }
    }

    return ParticleLayer::maxOverLifeValue * 1.25f;
  }

  struct Canvas {
    ImVec2 min;
    ImVec2 max;
    float pad = 0.0f;
    float top = 2.0f;

    [[nodiscard]] ImVec2 toScreen(const float t, const float value) const
    {
      return {min.x + pad + t * (max.x - min.x - 2.0f * pad),
              max.y - pad - value / top * (max.y - min.y - 2.0f * pad)};
    }

    [[nodiscard]] float timeAt(const float x) const
    {
      return (x - min.x - pad) / std::max(1.0f, max.x - min.x - 2.0f * pad);
    }

    [[nodiscard]] float valueAt(const float y) const
    {
      return (max.y - pad - y) / std::max(1.0f, max.y - min.y - 2.0f * pad) * top;
    }
  };

  [[nodiscard]] std::optional<size_t> hitKey(const Canvas& canvas, const std::vector<ParticleCurveKey>& keys,
                                             const ImVec2& mouse, const float radius)
  {
    std::optional<size_t> best;
    float bestDistance = radius * radius;

    for (size_t i = 0; i < keys.size(); ++i)
    {
      const ImVec2 at = canvas.toScreen(keys[i].t, keys[i].value);
      const float dx = at.x - mouse.x;
      const float dy = at.y - mouse.y;
      const float distance = dx * dx + dy * dy;
      if (distance <= bestDistance)
      {
        bestDistance = distance;
        best = i;
      }
    }

    return best;
  }

  void drawCanvas(const Canvas& canvas, const std::vector<ParticleCurveKey>& keys,
                  const std::optional<size_t>& selected, const float dot)
  {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(canvas.min, canvas.max, gc::u32Dimmed(theme::inset), 5.0f);
    dl->PushClipRect(canvas.min, canvas.max, true);

    const ImVec2 oneLeft = canvas.toScreen(0.0f, 1.0f);
    const ImVec2 oneRight = canvas.toScreen(1.0f, 1.0f);
    dl->AddLine(oneLeft, oneRight, gc::u32Dimmed(theme::line), 1.0f);

    std::vector<ImVec2> points;
    if (keys.empty() || keys.front().t > 0.0f)
    {
      points.push_back(canvas.toScreen(0.0f, particleCurveEdit::evaluate(keys, 0.0f)));
    }

    for (const auto& key : keys)
    {
      points.push_back(canvas.toScreen(key.t, key.value));
    }

    if (keys.empty() || keys.back().t < 1.0f)
    {
      points.push_back(canvas.toScreen(1.0f, particleCurveEdit::evaluate(keys, 1.0f)));
    }

    dl->AddPolyline(points.data(), static_cast<int>(points.size()), gc::u32Dimmed(theme::accent), ImDrawFlags_None,
                    1.5f);

    for (size_t i = 0; i < keys.size(); ++i)
    {
      const ImVec2 at = canvas.toScreen(keys[i].t, keys[i].value);
      if (selected && *selected == i)
      {
        dl->AddCircleFilled(at, dot * 1.5f, gc::u32Dimmed(theme::t1));
        dl->AddCircleFilled(at, dot, gc::u32Dimmed(theme::accent));
      }
      else
      {
        dl->AddCircleFilled(at, dot, gc::u32Dimmed(theme::accent));
      }
    }

    char text[16];
    std::snprintf(text, sizeof(text), "%g", canvas.top);
    dl->AddText(ImVec2(canvas.min.x + 4.0f, canvas.min.y + 2.0f), gc::u32Dimmed(theme::t3), text);

    dl->PopClipRect();
    dl->AddRect(canvas.min, canvas.max, gc::u32Dimmed(theme::line2), 5.0f);
  }
}

bool ParticleCurveEditor::display(const char* label, std::vector<ParticleCurveKey>& keys)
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
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  const ImVec2 size(std::max(1.0f, ImGui::GetContentRegionAvail().x), fontSize * 6.5f);

  ImGui::InvisibleButton("##canvas", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);

  if (!m_dragging)
  {
    m_top = niceTop(keys);
  }

  const Canvas canvas{origin, ImVec2(origin.x + size.x, origin.y + size.y), fontSize * 0.45f, m_top};
  const ImVec2 mouse = ImGui::GetIO().MousePos;
  const float hitRadius = fontSize * 0.55f;

  if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
  {
    if (const auto hit = hitKey(canvas, keys, mouse, hitRadius))
    {
      m_selected = hit;
      m_dragging = true;
      m_dragMouseX = mouse.x;
      m_dragMouseY = mouse.y;
      m_dragKey = keys[*hit];
    }
    else if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
    {
      if (const auto added = addKeyAt(keys, canvas.timeAt(mouse.x)))
      {
        keys[*added].value = canvas.valueAt(mouse.y);
        clampKey(keys[*added]);
        m_selected = added;
        m_dragging = true;
        m_dragMouseX = mouse.x;
        m_dragMouseY = mouse.y;
        m_dragKey = keys[*added];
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
    const auto hit = hitKey(canvas, keys, mouse, hitRadius);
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
    ParticleCurveKey target{clampTime(m_dragKey.t + canvas.timeAt(mouse.x) - canvas.timeAt(m_dragMouseX)),
                            m_dragKey.value + canvas.valueAt(mouse.y) - canvas.valueAt(m_dragMouseY)};
    clampKey(target);

    const ParticleCurveKey& current = keys[*m_selected];
    if (target.t != current.t || target.value != current.value)
    {
      m_selected = moveKey(keys, *m_selected, target.t);
      keys[*m_selected].value = target.value;
      changed = true;
    }
  }

  const bool hovered = ImGui::IsItemHovered();
  drawCanvas(canvas, keys, m_selected, fontSize * 0.3f);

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

    float value = keys[*m_selected].value;
    if (gc::labeledDrag("Value", &value, 0.01f))
    {
      keys[*m_selected].value = value;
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

void ParticleCurveEditor::clearSelection()
{
  m_selected.reset();
  m_dragging = false;
}
