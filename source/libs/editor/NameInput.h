#ifndef NAMEINPUT_H
#define NAMEINPUT_H

#include "ObjectNameField.h"
#include <imgui.h>
#include <algorithm>
#include <array>
#include <string>

// The ImGui text field behind an ObjectNameField: draws `text` under `id` and reports what ImGui saw.
[[nodiscard]] inline ObjectNameField::Report drawNameInput(const std::string& id, std::string& text)
{
  std::array<char, 256> chars{};
  text.copy(chars.data(), std::min(text.size(), chars.size() - 1));

  ObjectNameField::Report report;
  report.edited = ImGui::InputText(id.c_str(), chars.data(), chars.size());
  report.active = ImGui::IsItemActive();
  report.deactivatedAfterEdit = ImGui::IsItemDeactivatedAfterEdit();

  text = chars.data();
  return report;
}

#endif //NAMEINPUT_H
