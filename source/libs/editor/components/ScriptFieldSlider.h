#ifndef SCRIPTFIELDSLIDER_H
#define SCRIPTFIELDSLIDER_H

#include <imgui.h>
#include <imgui_internal.h>
#include <algorithm>
#include <cmath>
#include <string>
#include <utility>

// Three decimals, plus what a range narrower than 1 needs to still have values to pick.
[[nodiscard]] inline int scriptSliderDecimals(const float width)
{
  return width > 0.0f && width < 1.0f ? 3 + static_cast<int>(std::ceil(-std::log10(width))) : 3;
}

// Whether the mouse pressed the last item to drag it, rather than Ctrl+Clicked it to type.
[[nodiscard]] inline bool scriptSliderPressed()
{
  return ImGui::IsItemActivated() && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGui::GetIO().KeyCtrl;
}

// Whether a typed entry of the item just drawn was committed. wasTyping: it was taking text before it was drawn.
[[nodiscard]] inline bool scriptEntryCommitted(const bool wasTyping)
{
  return wasTyping && ImGui::IsItemDeactivated() && !ImGui::IsKeyPressed(ImGuiKey_Escape);
}

// A float, or a part of a vector, that the instance holds as NaN or infinite. The stand-in is not its value, so
// committing it unchanged is an edit too.
inline bool drawScriptNotFiniteFloat(const char* label, float& value)
{
  const bool typing = ImGui::TempInputIsActive(ImGui::GetID(label));
  const bool changed = ImGui::DragFloat(label, &value, 0.1f, 0.0f, 0.0f, "not finite");

  return scriptEntryCommitted(typing) || changed;
}

// The slider of a ranged field. True for an edit: a new value, or a press on a mixed slider, which may pick the
// value the primary object already holds.
inline bool drawScriptFieldSlider(const char* label, float& value, const std::pair<float, float>& range,
                                  const bool mixed, const char* shown = nullptr)
{
  const float previous = value;
  // shown replaces the number for a value that has none.
  const std::string format = shown ? std::string(shown)
    : "%." + std::to_string(scriptSliderDecimals(range.second - range.first)) + "f";
  const bool typing = ImGui::TempInputIsActive(ImGui::GetID(label));
  bool changed = ImGui::SliderFloat(label, &value, range.first, range.second, format.c_str(),
                                    ImGuiSliderFlags_AlwaysClamp);
  if (changed)
  {
    // ImGui rounds to the format after it clamps, which can leave the range.
    value = std::clamp(value, range.first, range.second);
    changed = mixed || value != previous;
  }

  // A value with no number takes whatever is picked, the one the stand-in shows included.
  if (shown)
  {
    return scriptSliderPressed() || scriptEntryCommitted(typing) || changed;
  }

  return changed || (mixed && scriptSliderPressed());
}

inline bool drawScriptFieldSlider(const char* label, int& value, const std::pair<int, int>& range, const bool mixed)
{
  const bool changed = ImGui::SliderInt(label, &value, range.first, range.second, "%d", ImGuiSliderFlags_AlwaysClamp);

  return changed || (mixed && scriptSliderPressed());
}

#endif //SCRIPTFIELDSLIDER_H
