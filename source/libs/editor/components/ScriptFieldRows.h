#ifndef SCRIPTFIELDROWS_H
#define SCRIPTFIELDROWS_H

#include "ScriptFieldDescription.h"
#include <imgui.h>
#include <nlohmann/json.hpp>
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

#endif //SCRIPTFIELDROWS_H
