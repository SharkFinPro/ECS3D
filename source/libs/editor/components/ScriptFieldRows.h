#ifndef SCRIPTFIELDROWS_H
#define SCRIPTFIELDROWS_H

#include "ScriptFieldDescription.h"
#include "ScriptFieldList.h"
#include <imgui.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <optional>
#include <string>

// How the Inspector lays out the values inside a script field, free of the widgets so the suite can test it.

// Calls draw(member, name) for each member that is not hidden, under its own id so that two of a kind do not share a
// popup. Whether any draw reported an edit.
template <typename Draw>
bool drawScriptMembers(const nlohmann::json& members, const Draw& draw)
{
  bool edited = false;

  for (const auto& member : members)
  {
    if (scriptFieldIsHidden(member))
    {
      continue;
    }

    const auto name = scriptFieldText(member, "name");
    ImGui::PushID(name.c_str());
    edited = draw(member, name) || edited;
    ImGui::PopID();
  }

  return edited;
}

// The parts of a number, vector or color as text, null standing for a NaN or infinite one.
[[nodiscard]] inline std::string scriptNotFiniteText(const nlohmann::json& value)
{
  const auto part = [](const nlohmann::json& number) {
    if (!number.is_number())
    {
      return std::string("not finite");
    }

    char text[64];
    std::snprintf(text, sizeof(text), "%.3f", number.get<double>());

    return std::string(text);
  };

  if (!value.is_array())
  {
    return part(value);
  }

  std::string text;
  for (const auto& number : value)
  {
    text += (text.empty() ? "" : ", ") + part(number);
  }

  return text;
}

// Writes 0, or the nearest bound of the range, over each part that is not finite.
inline void resetScriptNotFinite(const nlohmann::json& descriptor, nlohmann::json& value)
{
  const auto range = scriptFieldRange<float>(descriptor);
  const float reset = range ? std::clamp(0.0f, range->first, range->second) : 0.0f;

  if (value.is_null())
  {
    value = reset;
    return;
  }

  for (auto& part : value)
  {
    if (part.is_null())
    {
      part = reset;
    }
  }
}

// Such a value is not editable in place: it shows as text, with a Reset button unless a multi-selection disagrees
// on it. True when Reset changed it.
inline bool drawScriptNotFinite(const std::string& label, const nlohmann::json& descriptor, nlohmann::json& value,
                                const bool mixed)
{
  const auto text = scriptNotFiniteText(value);
  const bool reset = !mixed && ImGui::SmallButton("Reset");
  if (!mixed)
  {
    ImGui::SameLine();
  }
  ImGui::TextWrapped("%s: %s", label.substr(0, label.find("##")).c_str(), text.c_str());

  if (reset)
  {
    resetScriptNotFinite(descriptor, value);
  }

  return reset;
}

// A list element's buttons, on a line of their own: an element's widget can take the whole width.
inline void drawScriptElementButtons(const std::size_t index, const std::size_t count,
                                     std::optional<ScriptListAction>& action)
{
  using Kind = ScriptListAction::Kind;
  const auto button = [&action, index](const char* label, const Kind kind, const bool enabled) {
    ImGui::BeginDisabled(!enabled);
    if (ImGui::SmallButton(label))
    {
      action = ScriptListAction{ kind, index };
    }
    ImGui::EndDisabled();
  };

  // Spaced closer than items usually are, so that the row fits a narrow Inspector.
  const float gap = ImGui::GetStyle().ItemInnerSpacing.x;
  button("Up", Kind::moveUp, index > 0);
  ImGui::SameLine(0.0f, gap);
  button("Down", Kind::moveDown, index + 1 < count);
  ImGui::SameLine(0.0f, gap);
  button("Remove", Kind::remove, true);
}

#endif //SCRIPTFIELDROWS_H
