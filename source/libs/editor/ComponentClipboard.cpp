#include "ComponentClipboard.h"
#include "ClipboardText.h"
#include <objects/ComponentFieldDelta.h>
#include <objects/components/Component.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace {
  constexpr std::array<std::string_view, 3> identityKeys{ "type", "subType", "className" };

  nlohmann::json member(const nlohmann::json& object, const std::string_view key)
  {
    return object.is_object() ? object.value(key, nlohmann::json()) : nlohmann::json();
  }

  // Playback restarts when this number changes, so it is not a setting.
  bool isSetting(const std::string_view key)
  {
    return std::ranges::find(identityKeys, key) == identityKeys.end() && key != "restartSequence";
  }

  bool integerWithin(const nlohmann::json& value, const std::int64_t lowest, const std::int64_t highest)
  {
    if (value.is_number_unsigned())
    {
      return value.get<std::uint64_t>() <= static_cast<std::uint64_t>(highest);
    }

    return value.is_number_integer() && value.get<std::int64_t>() >= lowest && value.get<std::int64_t>() <= highest;
  }

  bool fitsInt32(const nlohmann::json& value)
  {
    return integerWithin(value, std::numeric_limits<std::int32_t>::min(), std::numeric_limits<std::int32_t>::max());
  }

  bool fitsFloat(const nlohmann::json& value)
  {
    return value.is_number() && std::abs(value.get<double>()) <= std::numeric_limits<float>::max();
  }

  bool fits(const nlohmann::json& current, const nlohmann::json& pasted);

  // A list may change length; an element past the end is held like the last one.
  bool fitsList(const nlohmann::json& current, const nlohmann::json& pasted)
  {
    for (std::size_t i = 0; i < pasted.size(); ++i)
    {
      const bool held = current.empty() ? !pasted[i].is_number() || fitsFloat(pasted[i])
                                        : fits(current[std::min(i, current.size() - 1)], pasted[i]);
      if (!held)
      {
        return false;
      }
    }

    return true;
  }

  // Whether the numbers in `pasted` can be held where `current` has its own.
  bool fits(const nlohmann::json& current, const nlohmann::json& pasted)
  {
    if (current.is_number_unsigned())
    {
      return integerWithin(pasted, 0, std::numeric_limits<std::uint32_t>::max());
    }

    if (current.is_number_integer())
    {
      return fitsInt32(pasted);
    }

    if (current.is_number_float())
    {
      return fitsFloat(pasted);
    }

    return !current.is_array() || !pasted.is_array() || fitsList(current, pasted);
  }

  bool fitsSetting(const std::string& key, const nlohmann::json& current, const nlohmann::json& pasted)
  {
    // A bit for each player slot, so unlike other unsigned settings it uses all 64 bits.
    if (key == "visibleToPlayers")
    {
      return pasted.is_number_unsigned() || (pasted.is_number_integer() && pasted.get<std::int64_t>() >= 0);
    }

    return fits(current, pasted);
  }

  // Whether a script field of the declared `type` can read `value`: clipboard text can be edited by hand.
  bool fitsField(const nlohmann::json& field, const nlohmann::json& value)
  {
    const auto type = member(field, "type");
    if (type == "enum")
    {
      const auto options = member(field, "options");
      return options.is_array() && std::find(options.begin(), options.end(), value) != options.end();
    }

    if (type == "float")
    {
      return fitsFloat(value);
    }

    if (type == "int")
    {
      return fitsInt32(value);
    }

    if (type == "vector2" || type == "vector3")
    {
      const std::size_t size = type == "vector2" ? 2 : 3;
      return value.is_array() && value.size() == size && std::ranges::all_of(value, fitsFloat);
    }

    return member(field, "value").type() == value.type();
  }

  // The source's value for a script field of the same name and declared type, if it has one.
  void pasteField(nlohmann::json& field, const nlohmann::json& sourceFields)
  {
    const auto match = std::ranges::find_if(sourceFields, [&field](const nlohmann::json& entry) {
      return member(entry, "name") == member(field, "name") && member(entry, "type") == member(field, "type")
             && member(entry, "asset") == member(field, "asset") && member(entry, "object") == member(field, "object")
             && member(entry, "element") == member(field, "element")
             && member(entry, "fields") == member(field, "fields");
    });

    // Fit is judged with the nulls filled in, since the target's own parts go there.
    if (match != sourceFields.end() && field.contains("value") && match->contains("value")
        && fitsField(field, componentFieldDelta::keepOwnParts(nullptr, (*match)["value"])))
    {
      auto pasted = componentFieldDelta::keepOwnParts(&field["value"], (*match)["value"]);
      field["value"] = std::move(pasted);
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

  std::optional<std::string> unfitValue(const nlohmann::json& target, const nlohmann::json& source)
  {
    for (const auto& [key, value] : target.items())
    {
      if (isSetting(key) && source.contains(key) && !fitsSetting(key, value, source.at(key)))
      {
        return "The copied value of " + key + " does not fit this component.";
      }
    }

    return std::nullopt;
  }

  nlohmann::json pastedState(const nlohmann::json& target, const nlohmann::json& source,
                             const uuids::uuid& targetObject)
  {
    nlohmann::json result = target;
    for (auto& [key, value] : result.items())
    {
      if (!isSetting(key) || !source.contains(key))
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
