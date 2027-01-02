#ifndef SCRIPTOBJECTREFERENCES_H
#define SCRIPTOBJECTREFERENCES_H

#include <nlohmann/json.hpp>
#include <string>
#include <unordered_map>
#include <uuid.h>

// The rules for a script field entry that names a scene object. A new field kind that holds references extends them.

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

// Points a reference at the new uuid of a copied object. `renamed` is keyed by canonical uuid text.
inline void retargetScriptObjectReference(nlohmann::json& entry,
                                          const std::unordered_map<std::string, std::string>& renamed)
{
  if (!isScriptObjectReference(entry))
  {
    return;
  }

  const auto value = entry.find("value");
  if (value == entry.end() || !value->is_string())
  {
    return;
  }

  if (const auto uuid = uuids::uuid::from_string(value->get<std::string>()))
  {
    if (const auto it = renamed.find(uuids::to_string(*uuid)); it != renamed.end())
    {
      *value = it->second;
    }
  }
}

#endif //SCRIPTOBJECTREFERENCES_H
