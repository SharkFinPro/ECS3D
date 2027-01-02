#ifndef SCRIPTFIELDDESCRIPTION_H
#define SCRIPTFIELDDESCRIPTION_H

#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

// What a script field's entry says about how to draw it. A saved file is hand-editable, so a value of the wrong
// kind counts as absent.

[[nodiscard]] inline std::string scriptFieldText(const nlohmann::json& field, const char* key)
{
  const auto text = field.find(key);
  return text != field.end() && text->is_string() ? text->get<std::string>() : std::string();
}

[[nodiscard]] inline bool scriptFieldIsHidden(const nlohmann::json& field)
{
  const auto hidden = field.find("hidden");
  return hidden != field.end() && hidden->is_boolean() && hidden->get<bool>();
}

// The members of an enum field; empty for an entry that lists none.
[[nodiscard]] inline std::vector<std::string> scriptFieldOptions(const nlohmann::json& field)
{
  std::vector<std::string> names;
  const auto options = field.find("options");
  if (options == field.end() || !options->is_array())
  {
    return names;
  }

  for (const auto& option : *options)
  {
    if (option.is_string())
    {
      names.push_back(option.get<std::string>());
    }
  }

  return names;
}

// The field's min and max, when both are numbers, in order and within `limit` of zero.
[[nodiscard]] inline std::optional<std::pair<double, double>> scriptFieldBounds(const nlohmann::json& field,
                                                                                const double limit)
{
  const auto min = field.find("min");
  const auto max = field.find("max");
  if (min == field.end() || max == field.end() || !min->is_number() || !max->is_number())
  {
    return std::nullopt;
  }

  const auto low = min->get<double>();
  const auto high = max->get<double>();
  // Written so that NaN fails too.
  if (!(low <= high && low >= -limit && high <= limit))
  {
    return std::nullopt;
  }

  return std::pair{ low, high };
}

// The slider bounds of a float or int field. Empty for bounds an ImGui slider cannot take: it asserts past half
// the range of the type.
template <typename T>
[[nodiscard]] std::optional<std::pair<T, T>> scriptFieldRange(const nlohmann::json& field)
{
  static_assert(std::is_same_v<T, float> || std::is_same_v<T, int>);

  const auto bounds = scriptFieldBounds(field, static_cast<double>(std::numeric_limits<T>::max() / 2));
  if (!bounds)
  {
    return std::nullopt;
  }

  const auto [low, high] = *bounds;
  if constexpr (std::is_same_v<T, int>)
  {
    if (std::ceil(low) > std::floor(high))
    {
      return std::nullopt;
    }

    return std::pair{ static_cast<int>(std::ceil(low)), static_cast<int>(std::floor(high)) };
  }
  else
  {
    return std::pair{ static_cast<float>(low), static_cast<float>(high) };
  }
}

// The description of a struct's member, null for a name it does not list.
[[nodiscard]] inline nlohmann::json scriptFieldMember(const nlohmann::json& descriptor, const std::string& name)
{
  if (const auto members = descriptor.find("fields"); members != descriptor.end())
  {
    for (const auto& member : *members)
    {
      if (scriptFieldText(member, "name") == name)
      {
        return member;
      }
    }
  }

  return {};
}

// Writes 0, or the nearest bound of the range, over each part that is not finite: a null.
inline void resetScriptNotFinite(const nlohmann::json& descriptor, nlohmann::json& value)
{
  if (value.is_object())
  {
    for (auto& [name, member] : value.items())
    {
      resetScriptNotFinite(scriptFieldMember(descriptor, name), member);
    }

    return;
  }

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

// The value a new element or a member with no saved one starts as.
[[nodiscard]] inline nlohmann::json scriptFieldDefault(const nlohmann::json& descriptor)
{
  const auto type = scriptFieldText(descriptor, "type");

  if (type == "struct")
  {
    auto value = nlohmann::json::object();
    if (const auto members = descriptor.find("fields"); members != descriptor.end())
    {
      for (const auto& member : *members)
      {
        value[scriptFieldText(member, "name")] = scriptFieldDefault(member);
      }
    }

    return value;
  }

  if (type == "enum")
  {
    const auto options = scriptFieldOptions(descriptor);
    return options.empty() ? std::string() : options.front();
  }

  static const nlohmann::json defaults = {
    { "float", 0.0 }, { "int", 0 }, { "bool", false }, { "string", "" },
    { "vector2", { 0.0, 0.0 } }, { "vector3", { 0.0, 0.0, 0.0 } }, { "list", nlohmann::json::array() }
  };

  return defaults.value(type, nlohmann::json());
}

#endif //SCRIPTFIELDDESCRIPTION_H
