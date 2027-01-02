#ifndef SCRIPTFIELDSLIDER_H
#define SCRIPTFIELDSLIDER_H

#include <imgui.h>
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

// The slider of a ranged field. True for an edit: a new value, or a press on a mixed slider, which may pick the
// value the primary object already holds.
inline bool drawScriptFieldSlider(const char* label, float& value, const std::pair<float, float>& range,
                                  const bool mixed)
{
  const float previous = value;
  const std::string format = "%." + std::to_string(scriptSliderDecimals(range.second - range.first)) + "f";
  bool changed = ImGui::SliderFloat(label, &value, range.first, range.second, format.c_str(),
                                    ImGuiSliderFlags_AlwaysClamp);
  if (changed)
  {
    // ImGui rounds to the format after it clamps, which can leave the range.
    value = std::clamp(value, range.first, range.second);
    changed = mixed || value != previous;
  }

  return changed || (mixed && scriptSliderPressed());
}

inline bool drawScriptFieldSlider(const char* label, int& value, const std::pair<int, int>& range, const bool mixed)
{
  const bool changed = ImGui::SliderInt(label, &value, range.first, range.second, "%d", ImGuiSliderFlags_AlwaysClamp);

  return changed || (mixed && scriptSliderPressed());
}

#endif //SCRIPTFIELDSLIDER_H
