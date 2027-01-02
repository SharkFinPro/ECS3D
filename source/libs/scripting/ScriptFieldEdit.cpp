#include "ScriptFieldEdit.h"

#include <PrintableText.h>
#include <ScriptObjectReferences.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>

namespace {
  bool isVectorValue(const nlohmann::json& value, const std::size_t size)
  {
    if (!value.is_array() || value.size() != size)
    {
      return false;
    }

    for (const auto& element : value)
    {
      if (!element.is_number())
      {
        return false;
      }
    }

    return true;
  }

  // A json integer is wider than int, and the native setter's get<int>() would narrow it silently.
  bool fitsInInt(const nlohmann::json& value)
  {
    if (value.is_number_unsigned())
    {
      return value.get<std::uint64_t>() <= static_cast<std::uint64_t>(std::numeric_limits<int>::max());
    }

    const auto wide = value.get<std::int64_t>();

    return wide >= static_cast<std::int64_t>(std::numeric_limits<int>::min())
        && wide <= static_cast<std::int64_t>(std::numeric_limits<int>::max());
  }
}

namespace {
  // Empty for a tag no value can match.
  std::optional<bool> matchesTag(const std::string& tag, const nlohmann::json& value)
  {
    if (tag == "float")
    {
      return value.is_number();
    }

    if (tag == "int")
    {
      return value.is_number_integer();
    }

    if (tag == "string" || tag == "enum")
    {
      return value.is_string();
    }

    if (tag == "bool")
    {
      return value.is_boolean();
    }

    if (tag == "vector3")
    {
      return isVectorValue(value, 3);
    }

    return tag == "vector2" ? std::optional(isVectorValue(value, 2)) : std::nullopt;
  }

  std::string rejectSingleValue(const std::string& name, const std::string& tag, const nlohmann::json& value)
  {
    if (tag == "int" && value.is_number_integer() && !fitsInInt(value))
    {
      return "field '" + name + "' value is out of range for int";
    }

    // The bridge keeps what the instance holds in a part that is null.
    if (scriptValueIsNonFinite(tag, value))
    {
      return {};
    }

    const auto matches = matchesTag(tag, value);
    if (!matches)
    {
      return "field '" + name + "' has unsupported type " + tag;
    }

    return *matches ? std::string() : "field '" + name + "' value does not match type " + tag;
  }

  std::string rejectValue(const std::string& name, const std::string& tag, const nlohmann::json& value,
                          const nlohmann::json* exposed);

  std::string rejectListShape(const std::string& name, const nlohmann::json& value)
  {
    if (!value.is_array())
    {
      return "field '" + name + "' value does not match type list";
    }

    if (value.size() > maxScriptListElements)
    {
      return "field '" + name + "' has more than " + std::to_string(maxScriptListElements) + " elements";
    }

    return {};
  }

  // Why the entry is not one for an exposed field of that type.
  std::string rejectEntry(const nlohmann::json& field, const std::string* cachedType)
  {
    if (!field.contains("name") || !field.contains("type") || !field.contains("value")
        || !field.at("name").is_string() || !field.at("type").is_string())
    {
      return "field entry is missing name, type or value";
    }

    // Both can come from a client and are quoted in the reason.
    const auto name = printableText(field.at("name").get<std::string>());
    const auto tag = field.at("type").get<std::string>();

    if (!cachedType)
    {
      return "field '" + name + "' is not exposed by the script";
    }

    if (tag != *cachedType)
    {
      return "field '" + name + "' is " + *cachedType + " but the edit says " + printableText(tag);
    }

    return {};
  }

  std::string rejectList(const std::string& name, const nlohmann::json& value, const nlohmann::json& element)
  {
    if (auto reason = rejectListShape(name, value); !reason.empty())
    {
      return reason;
    }

    for (std::size_t i = 0; i < value.size(); ++i)
    {
      const auto tag = element.at("type").get<std::string>();
      if (auto reason = rejectValue(name + "[" + std::to_string(i) + "]", tag, value[i], &element); !reason.empty())
      {
        return reason;
      }
    }

    return {};
  }

  // A member the value leaves out is kept, and one the struct does not have is ignored.
  std::string rejectStruct(const std::string& name, const nlohmann::json& value, const nlohmann::json& members)
  {
    if (!value.is_object())
    {
      return "field '" + name + "' value does not match type struct";
    }

    for (const auto& member : members)
    {
      const auto memberName = member.at("name").get<std::string>();
      const auto found = value.find(memberName);
      if (found == value.end())
      {
        continue;
      }

      const auto tag = member.at("type").get<std::string>();
      if (auto reason = rejectValue(name + "." + memberName, tag, *found, &member); !reason.empty())
      {
        return reason;
      }
    }

    return {};
  }

  // `exposed` describes the value as the instance has it, never as the edit claims it.
  std::string rejectValue(const std::string& name, const std::string& tag, const nlohmann::json& value,
                          const nlohmann::json* exposed)
  {
    if (tag != "list" && tag != "struct")
    {
      return rejectSingleValue(name, tag, value);
    }

    const char* key = tag == "list" ? "element" : "fields";
    if (!exposed || !exposed->contains(key))
    {
      return "field '" + name + "' has no description of its " + key;
    }

    return tag == "list" ? rejectList(name, value, exposed->at(key)) : rejectStruct(name, value, exposed->at(key));
  }
}

namespace {
  std::string entryName(const nlohmann::json& field)
  {
    if (!field.is_object())
    {
      return {};
    }

    const auto name = field.find("name");
    return name != field.end() && name->is_string() ? name->get<std::string>() : std::string();
  }

  // The field `name` was formerly, and the place of `name` among its former names; nullptr for a current name.
  const scripting::FieldNames* renamedField(const std::string& name,
                                            const std::vector<scripting::FieldNames>& exposed,
                                            std::size_t& rank)
  {
    if (std::ranges::any_of(exposed, [&name](const auto& field) { return field.name == name; }))
    {
      return nullptr;
    }

    for (const auto& field : exposed)
    {
      const auto found = std::ranges::find(field.formerNames, name);
      if (found != field.formerNames.end())
      {
        rank = static_cast<std::size_t>(found - field.formerNames.begin());
        return &field;
      }
    }

    return nullptr;
  }

  // Whether another entry that reaches `target` takes it ahead of the former name at `rank`.
  bool isOutranked(const nlohmann::json& fields, const std::vector<scripting::FieldNames>& exposed,
                   const scripting::FieldNames& target, const std::size_t rank)
  {
    return std::any_of(fields.begin(), fields.end(), [&exposed, &target, rank](const nlohmann::json& other)
    {
      const auto name = entryName(other);
      std::size_t otherRank = 0;

      return name == target.name || (renamedField(name, exposed, otherRank) == &target && otherRank < rank);
    });
  }
}

namespace scripting {
  nlohmann::json renameFormerFields(const nlohmann::json& fields, const std::vector<FieldNames>& exposed)
  {
    auto renamed = nlohmann::json::array();

    for (const auto& field : fields)
    {
      std::size_t rank = 0;
      const auto* target = renamedField(entryName(field), exposed, rank);

      if (!target)
      {
        renamed.push_back(field);
      }
      else if (!isOutranked(fields, exposed, *target, rank))
      {
        renamed.push_back(field);
        renamed.back()["name"] = target->name;
      }
    }

    return renamed;
  }

  std::string rejectFieldEdit(const nlohmann::json& field, const std::string* cachedType,
                              const nlohmann::json* exposed)
  {
    if (auto reason = rejectEntry(field, cachedType); !reason.empty())
    {
      return reason;
    }

    const auto name = printableText(field.at("name").get<std::string>());

    return rejectValue(name, *cachedType, field.at("value"), exposed);
  }

  std::string rejectSavedField(const nlohmann::json& field, const std::string* cachedType)
  {
    if (auto reason = rejectEntry(field, cachedType); !reason.empty())
    {
      return reason;
    }

    const auto name = printableText(field.at("name").get<std::string>());
    const auto& value = field.at("value");
    if (*cachedType == "struct")
    {
      return value.is_object() ? std::string() : "field '" + name + "' value does not match type struct";
    }

    if (*cachedType == "list")
    {
      return rejectListShape(name, value);
    }

    return rejectSingleValue(name, *cachedType, value);
  }
}
