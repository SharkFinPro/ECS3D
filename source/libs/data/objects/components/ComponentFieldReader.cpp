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

  glm::vec3 readVec3(const Component& component, const nlohmann::json& value, const char* field,
                     const glm::vec3& current, const NonNumber nonNumber)
  {
    if (value.is_null())
    {
      warnNotFinite(component, field);
      return current;
    }

    glm::vec3 result = current;
    bool complete = true;
    bool notFinite = false;

    for (int axis = 0; axis < 3; ++axis)
    {
      const Outcome outcome = readElement(value.at(static_cast<std::size_t>(axis)), nonNumber, result[axis]);
      complete = complete && outcome == Outcome::read;
      notFinite = notFinite || outcome == Outcome::notFinite;
    }

    if (notFinite)
    {
      warnNotFinite(component, field);
    }

    return complete ? result : current;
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

  void requireFinite(const glm::vec3& value, const char* refusal)
  {
    if (!finiteCheck::isFinite(value))
    {
      throw RefusedPayload(refusal);
    }
  }
}
