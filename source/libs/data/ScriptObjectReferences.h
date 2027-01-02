#ifndef SCRIPTOBJECTREFERENCES_H
#define SCRIPTOBJECTREFERENCES_H

#include <nlohmann/json.hpp>
#include <algorithm>
#include <string>
#include <unordered_map>
#include <uuid.h>

// The rules for the scene objects a script field names. A field entry and a struct's member are described alike.

[[nodiscard]] inline bool isScriptObjectReference(const nlohmann::json& entry)
{
  if (!entry.is_object())
  {
    return false;
  }

  const auto type = entry.find("type");
  const auto marked = entry.find("object");

  return type != entry.end() && *type == "string" && marked != entry.end() && *marked == true;
}

// Whether the value is a float or vector holding the null written for a NaN or infinite number.
[[nodiscard]] inline bool scriptValueIsNonFinite(const std::string& type, const nlohmann::json& value)
{
  if (type == "float")
  {
    return value.is_null();
  }

  const std::size_t size = type == "vector2" ? 2 : type == "vector3" ? 3 : 0;
  const auto isNull = [](const nlohmann::json& element) { return element.is_null(); };
  const auto isNumberOrNull = [](const nlohmann::json& element) { return element.is_null() || element.is_number(); };

  return value.is_array() && value.size() == size && std::ranges::any_of(value, isNull)
         && std::ranges::all_of(value, isNumberOrNull);
}

template <typename Json, typename Visit>
void forEachScriptValue(const nlohmann::json& descriptor, Json& value, const std::string& suffix, const Visit& visit,
                        int depth = 0);

template <typename Json, typename Visit>
void forEachScriptMember(const nlohmann::json& members, Json& structure, const std::string& suffix, const Visit& visit,
                         const int depth)
{
  if (!structure.is_object() || !members.is_array())
  {
    return;
  }

  for (const auto& member : members)
  {
    const auto name = member.is_object() ? member.find("name") : member.end();
    if (name == member.end() || !name->is_string())
    {
      continue;
    }

    const auto key = name->template get<std::string>();
    if (structure.contains(key))
    {
      forEachScriptValue(member, structure.at(key), suffix + "." + key, visit, depth);
    }
  }
}

// Calls visit(descriptor, value, suffix) for each single value a field holds: the value itself, or the members of a
// struct, whose place under `suffix` reads as .target.
template <typename Json, typename Visit>
void forEachScriptValue(const nlohmann::json& descriptor, Json& value, const std::string& suffix, const Visit& visit,
                        const int depth)
{
  const auto type = descriptor.is_object() ? descriptor.find("type") : descriptor.end();
  if (type == descriptor.end() || *type != "struct")
  {
    visit(descriptor, value, suffix);
    return;
  }

  // A struct's members are single values.
  const auto members = descriptor.find("fields");
  if (depth < 1 && members != descriptor.end())
  {
    forEachScriptMember(*members, value, suffix, visit, depth + 1);
  }
}

// Points a field's references at the new uuids of copied objects. `renamed` is keyed by canonical uuid text.
inline void retargetScriptObjectReference(nlohmann::json& entry,
                                          const std::unordered_map<std::string, std::string>& renamed)
{
  const auto value = entry.is_object() ? entry.find("value") : entry.end();
  if (value == entry.end())
  {
    return;
  }

  forEachScriptValue(entry, *value, "",
    [&renamed](const nlohmann::json& descriptor, nlohmann::json& single, const std::string&) {
      if (!isScriptObjectReference(descriptor) || !single.is_string())
      {
        return;
      }

      if (const auto uuid = uuids::uuid::from_string(single.get<std::string>()))
      {
        if (const auto it = renamed.find(uuids::to_string(*uuid)); it != renamed.end())
        {
          single = it->second;
        }
      }
    });
}

#endif //SCRIPTOBJECTREFERENCES_H
