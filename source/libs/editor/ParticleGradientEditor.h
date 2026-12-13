#ifndef PARTICLEGRADIENTEDITOR_H
#define PARTICLEGRADIENTEDITOR_H

#include <particles/ParticleEffect.h>
#include <cstddef>
#include <optional>
#include <vector>

// An editable over-life color gradient: a strip over a checkerboard with a marker per key, and exact Time and Color
// fields for the selected one. A whole drag is one ImGui item held active, so the caller's coalescing sees a single
// edit.
class ParticleGradientEditor {
public:
  // True when the keys changed this frame.
  [[nodiscard]] bool display(const char* label, std::vector<ParticleColorKey>& keys);

  // For a switch to other keys (another layer or effect), so no key stays selected by index alone.
  void clearSelection();

private:
  std::optional<size_t> m_selected;
  bool m_dragging = false;
  // The drag moves the key by the mouse's offset from here.
  float m_dragMouseX = 0.0f;
  float m_dragTime = 0.0f;
};

#endif //PARTICLEGRADIENTEDITOR_H
