#ifndef PARTICLECURVEEDITOR_H
#define PARTICLECURVEEDITOR_H

#include <particles/ParticleEffect.h>
#include <cstddef>
#include <optional>
#include <vector>

// An editable over-life curve: a canvas to add, drag and remove keys, and exact Time and Value fields for the
// selected one. A whole drag is one ImGui item held active, so the caller's coalescing sees a single edit.
class ParticleCurveEditor {
public:
  // True when the keys changed this frame.
  [[nodiscard]] bool display(const char* label, std::vector<ParticleCurveKey>& keys);

  // For a switch to other keys (another layer or effect), so no key stays selected by index alone.
  void clearSelection();

private:
  std::optional<size_t> m_selected;
  bool m_dragging = false;
  // Frozen while dragging, so the scale does not move under the mouse.
  float m_top = 2.0f;
  // The drag moves the key by the mouse's offset from here, so a purely vertical drag keeps the time exact.
  float m_dragMouseX = 0.0f;
  float m_dragMouseY = 0.0f;
  ParticleCurveKey m_dragKey;
};

#endif //PARTICLECURVEEDITOR_H
