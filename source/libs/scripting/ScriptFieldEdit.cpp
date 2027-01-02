#include "ScriptFieldEdit.h"

#include <PrintableText.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>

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

  std::string rejectFieldEdit(const nlohmann::json& field, const std::string* cachedType)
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

    const auto& value = field.at("value");

    bool matches;
    if (tag == "float")
    {
      matches = value.is_number();
    }
    else if (tag == "int")
    {
      if (value.is_number_integer() && !fitsInInt(value))
      {
        return "field '" + name + "' value is out of range for int";
      }

      matches = value.is_number_integer();
    }
    else if (tag == "string" || tag == "enum")
    {
      matches = value.is_string();
    }
    else if (tag == "bool")
    {
      matches = value.is_boolean();
    }
    else if (tag == "vector3")
    {
      matches = isVectorValue(value, 3);
    }
    else if (tag == "vector2")
    {
      matches = isVectorValue(value, 2);
    }
    else
    {
      return "field '" + name + "' has unsupported type " + tag;
    }

    if (!matches)
    {
      return "field '" + name + "' value does not match type " + tag;
    }

    return {};
  }
}
