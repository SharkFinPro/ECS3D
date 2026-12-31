#include "ComponentClipboard.h"
#include "ClipboardText.h"
#include <objects/components/Component.h>
#include <algorithm>
#include <array>

namespace {
  constexpr std::array<std::string_view, 3> identityKeys{ "type", "subType", "className" };

  nlohmann::json member(const nlohmann::json& object, const std::string_view key)
  {
    return object.is_object() ? object.value(key, nlohmann::json()) : nlohmann::json();
  }

  // A value the field's widget can read in place of `current`: clipboard text can be edited by hand.
  bool sameShape(const nlohmann::json& current, const nlohmann::json& pasted)
  {
    if (current.is_number())
    {
      return pasted.is_number();
    }

    if (current.is_array())
    {
      return pasted.is_array() && std::ranges::equal(current, pasted, sameShape);
    }

    return current.type() == pasted.type();
  }

  // The source's value for a script field of the same name and declared type, if it has one.
  void pasteField(nlohmann::json& field, const nlohmann::json& sourceFields)
  {
    const auto match = std::ranges::find_if(sourceFields, [&field](const nlohmann::json& entry) {
      return member(entry, "name") == member(field, "name") && member(entry, "type") == member(field, "type")
             && member(entry, "asset") == member(field, "asset");
    });

    if (match != sourceFields.end() && field.contains("value") && match->contains("value")
        && sameShape(field["value"], (*match)["value"]))
    {
      field["value"] = (*match)["value"];
    }
  }

  bool isSelfJoint(const std::string& key, const nlohmann::json& value, const uuids::uuid& targetObject)
  {
    return key == "connectedObject" && value.is_string()
           && uuids::uuid::from_string(value.get<std::string>()) == targetObject;
  }
}

namespace componentClipboard {
  std::optional<std::string> copyText(Component& component)
  {
    return clipboardText::write(clipboardKind, component.serialize());
  }

  std::optional<std::string> kindMismatch(const nlohmann::json& target, const nlohmann::json& source)
  {
    const bool same = std::ranges::all_of(identityKeys, [&](const std::string_view key) {
      return member(target, key) == member(source, key);
    });

    if (same)
    {
      return std::nullopt;
    }

    std::string name;
    for (const auto key : identityKeys)
    {
      if (const auto value = member(target, key); value.is_string())
      {
        name = value.get<std::string>();
      }
    }

    return "The clipboard holds a different kind of component than " + name + ".";
  }

  nlohmann::json pastedState(const nlohmann::json& target, const nlohmann::json& source,
                             const uuids::uuid& targetObject)
  {
    nlohmann::json result = target;
    for (auto& [key, value] : result.items())
    {
      if (std::ranges::find(identityKeys, key) != identityKeys.end() || !source.contains(key))
      {
        continue;
      }

      const auto& pasted = source.at(key);
      if (key == "fields" && value.is_array())
      {
        for (auto& field : value)
        {
          pasteField(field, pasted);
        }
      }
      else if (!isSelfJoint(key, pasted, targetObject))
      {
        value = pasted;
      }
    }

    return result;
  }
}
