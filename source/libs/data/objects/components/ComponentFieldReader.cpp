#include "ComponentFieldReader.h"
#include "Component.h"
#include "FiniteCheck.h"
#include "../Object.h"
#include "Log.h"
#include <nlohmann/json.hpp>
#include <cmath>
#include <limits>
#include <string>

namespace {
  enum class Outcome {
    read,
    notFinite,
    skipped
  };

  Outcome readElement(const nlohmann::json& value, const componentField::NonNumber nonNumber, float& result)
  {
    if (value.is_null())
    {
      return Outcome::notFinite;
    }

    if (!value.is_number() && nonNumber == componentField::NonNumber::skipped)
    {
      return Outcome::skipped;
    }

    // Checked as a double: converting one outside float's range is undefined.
    if (value.is_number() && !(std::abs(value.get<double>()) <= std::numeric_limits<float>::max()))
    {
      return Outcome::notFinite;
    }

    result = value.get<float>();

    return Outcome::read;
  }

  template <typename Vector>
  Vector readVector(const Component& component, const nlohmann::json& value, const char* field, const Vector& current,
                    const componentField::NonNumber nonNumber)
  {
    if (value.is_null())
    {
      componentField::warnNotFinite(component, field);
      return current;
    }

    Vector result = current;
    bool complete = true;
    bool notFinite = false;

    for (int axis = 0; axis < Vector::length(); ++axis)
    {
      const Outcome outcome = readElement(value.at(static_cast<std::size_t>(axis)), nonNumber, result[axis]);
      complete = complete && outcome == Outcome::read;
      notFinite = notFinite || outcome == Outcome::notFinite;
    }

    if (notFinite)
    {
      componentField::warnNotFinite(component, field);
    }

    return complete ? result : current;
  }
}

namespace componentField {
  float readFloat(const Component& component, const nlohmann::json& value, const char* field, const float current,
                  const NonNumber nonNumber)
  {
    float result = current;
    if (readElement(value, nonNumber, result) == Outcome::notFinite)
    {
      warnNotFinite(component, field);
    }

    return result;
  }

  glm::vec2 readVec2(const Component& component, const nlohmann::json& value, const char* field,
                     const glm::vec2& current, const NonNumber nonNumber)
  {
    return readVector(component, value, field, current, nonNumber);
  }

  glm::vec3 readVec3(const Component& component, const nlohmann::json& value, const char* field,
                     const glm::vec3& current, const NonNumber nonNumber)
  {
    return readVector(component, value, field, current, nonNumber);
  }

  std::optional<float> readOptionalFloat(const Component& component, const nlohmann::json& data, const char* key,
                                         const float current)
  {
    const auto it = data.find(key);
    if (it == data.end())
    {
      return std::nullopt;
    }

    return readFloat(component, *it, key, current, NonNumber::skipped);
  }

  std::optional<bool> readBool(const char* owner, const nlohmann::json& data, const char* key)
  {
    const auto it = data.find(key);
    if (it == data.end())
    {
      return std::nullopt;
    }

    if (!it->is_boolean())
    {
      throw RefusedPayload(std::string(owner) + ": " + key + " is not a bool");
    }

    return it->get<bool>();
  }

  std::optional<uuids::uuid> readUuid(const char* owner, const nlohmann::json& data, const char* key)
  {
    const auto it = data.find(key);
    if (it == data.end())
    {
      return std::nullopt;
    }

    if (!it->is_string())
    {
      throw RefusedPayload(std::string(owner) + ": " + key + " is not a string");
    }

    const std::string text = it->get<std::string>();
    if (text.empty())
    {
      return uuids::uuid{};
    }

    const auto parsed = uuids::uuid::from_string(text);
    if (!parsed.has_value())
    {
      throw RefusedPayload(std::string(owner) + ": " + key + " is not a uuid");
    }

    return *parsed;
  }

  std::optional<std::uint32_t> readRestartSequence(const char* owner, const nlohmann::json& data)
  {
    const auto it = data.find("restartSequence");
    if (it == data.end())
    {
      return std::nullopt;
    }

    constexpr std::uint64_t maxValue = std::numeric_limits<std::uint32_t>::max();

    if (it->is_number_unsigned() && it->get<std::uint64_t>() <= maxValue)
    {
      return static_cast<std::uint32_t>(it->get<std::uint64_t>());
    }

    if (it->is_number_integer() && !it->is_number_unsigned() && it->get<std::int64_t>() >= 0
        && static_cast<std::uint64_t>(it->get<std::int64_t>()) <= maxValue)
    {
      return static_cast<std::uint32_t>(it->get<std::int64_t>());
    }

    throw RefusedPayload(std::string(owner) + ": restartSequence is not a uint32");
  }

  void warnNotFinite(const Component& component, const char* field)
  {
    const Object* owner = component.getOwner();
    const std::string subject = owner != nullptr ? "Object '" + owner->getName() + "': " : "";

    Log::warn(LogCategory::assets, subject + componentTypeToString.at(component.getPackedType()) + " " + field
      + " is not a finite number; keeping the current value.");
  }

  void requireFinite(const float value, const char* refusal)
  {
    if (!finiteCheck::isFinite(value))
    {
      throw RefusedPayload(refusal);
    }
  }

  void requireFinite(const glm::vec2& value, const char* refusal)
  {
    if (!finiteCheck::isFinite(value))
    {
      throw RefusedPayload(refusal);
    }
  }

  void requireFinite(const glm::vec3& value, const char* refusal)
  {
    if (!finiteCheck::isFinite(value))
    {
      throw RefusedPayload(refusal);
    }
  }
}
