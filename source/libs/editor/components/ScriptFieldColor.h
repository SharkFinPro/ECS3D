#ifndef SCRIPTFIELDCOLOR_H
#define SCRIPTFIELDCOLOR_H

#include <nlohmann/json.hpp>
#include <string>

// Whether a script field is a vector3 marked as a color, so it is drawn as a color picker.
[[nodiscard]] inline bool scriptFieldIsColor(const nlohmann::json& field)
{
  if (!field.is_object())
  {
    return false;
  }

  const auto type = field.find("type");
  const auto color = field.find("color");
  return type != field.end() && type->is_string() && type->get<std::string>() == "vector3"
      && color != field.end() && color->is_boolean() && color->get<bool>();
}

#endif //SCRIPTFIELDCOLOR_H
