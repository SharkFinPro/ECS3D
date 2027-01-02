#ifndef SCRIPTFIELDLIST_H
#define SCRIPTFIELDLIST_H

#include "ScriptFieldDescription.h"
#include <ScriptObjectReferences.h>
#include <nlohmann/json.hpp>
#include <cstddef>
#include <string>
#include <utility>

// What the Inspector does to a list or struct value, free of ImGui so the suite can test it.

// A button press on a list, applied once every element has been drawn.
struct ScriptListAction {
  enum class Kind { add, remove, moveUp, moveDown };

  Kind kind = Kind::add;
  std::size_t index = 0;
};

inline bool appendScriptElement(nlohmann::json& list, const nlohmann::json& element)
{
  if (list.size() >= maxScriptListElements)
  {
    return false;
  }

  auto added = list.empty() ? scriptFieldDefault(element) : nlohmann::json(list.back());
  // NaN and infinity are written as null, which is not copied: the new element gets what Reset would write.
  resetScriptNotFinite(element, added);
  list.push_back(std::move(added));

  return true;
}

// Swaps an element with the one after it.
inline bool swapScriptElements(nlohmann::json& list, const std::size_t first)
{
  if (first + 1 >= list.size())
  {
    return false;
  }

  std::swap(list[first], list[first + 1]);

  return true;
}

// Whether anything changed. Add copies the last element, else starts from the kind's default.
inline bool applyScriptListAction(nlohmann::json& list, const nlohmann::json& element, const ScriptListAction action)
{
  if (!list.is_array())
  {
    return false;
  }

  switch (action.kind)
  {
    case ScriptListAction::Kind::add:
      return appendScriptElement(list, element);

    case ScriptListAction::Kind::remove:
      if (action.index >= list.size())
      {
        return false;
      }
      list.erase(action.index);
      return true;

    case ScriptListAction::Kind::moveUp:
      return action.index > 0 && swapScriptElements(list, action.index - 1);

    case ScriptListAction::Kind::moveDown:
      return swapScriptElements(list, action.index);
  }

  return false;
}

#endif //SCRIPTFIELDLIST_H
