#ifndef JSONBODY_H
#define JSONBODY_H

#include <nlohmann/json.hpp>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <string>
#include <utility>

// What the animation codecs share to read a JSON body without throwing.
namespace jsonBody {
  // Null when object is not an object or lacks the key.
  [[nodiscard]] inline const nlohmann::json* member(const nlohmann::json& object, const char* key)
  {
    if (!object.is_object())
    {
      return nullptr;
    }

    const auto found = object.find(key);
    return found == object.end() ? nullptr : &*found;
  }

  [[nodiscard]] inline bool hasVersion(const nlohmann::json& body, const int expected)
  {
    const nlohmann::json* version = member(body, "version");
    return version && version->is_number_integer() && *version == expected;
  }

  [[nodiscard]] inline bool readString(const nlohmann::json* value, std::string& out)
  {
    if (!value || !value->is_string())
    {
      return false;
    }

    out = value->get<std::string>();
    return true;
  }

  [[nodiscard]] inline bool readFloat(const nlohmann::json* value, float& out)
  {
    // Bounded as a double: narrowing a number outside the float range is undefined.
    if (!value || !value->is_number() ||
        !(std::abs(value->get<double>()) <= std::numeric_limits<float>::max()))
    {
      return false;
    }

    out = value->get<float>();
    return true;
  }

  template <std::size_t Count>
  [[nodiscard]] bool readFloats(const nlohmann::json* value, std::array<float, Count>& out)
  {
    if (!value || !value->is_array() || value->size() != Count)
    {
      return false;
    }

    for (std::size_t i = 0; i < Count; ++i)
    {
      if (!readFloat(&(*value)[i], out[i]))
      {
        return false;
      }
    }

    return true;
  }

  inline std::nullopt_t refuse(std::string* problem, std::string why)
  {
    if (problem)
    {
      *problem = std::move(why);
    }

    return std::nullopt;
  }
}

#endif //JSONBODY_H
