#ifndef COMPONENTCLIPBOARD_H
#define COMPONENTCLIPBOARD_H

#include <nlohmann/json.hpp>
#include <uuid.h>
#include <optional>
#include <string>
#include <string_view>

class Component;

// Copy Component and Paste Values, over serialize() json.
namespace componentClipboard {
  inline constexpr std::string_view clipboardKind = "component";

  [[nodiscard]] std::optional<std::string> copyText(Component& component);

  // Why `source` cannot be pasted onto the component that serialized `target`, or nullopt when it can.
  [[nodiscard]] std::optional<std::string> kindMismatch(const nlohmann::json& target, const nlohmann::json& source);

  // Why a number in `source` cannot be held by the value it would replace, or nullopt when they all can.
  [[nodiscard]] std::optional<std::string> unfitValue(const nlohmann::json& target, const nlohmann::json& source);

  // `target` with the values `source` also has. `targetObject` owns the target component.
  [[nodiscard]] nlohmann::json pastedState(const nlohmann::json& target, const nlohmann::json& source,
                                           const uuids::uuid& targetObject);
}

#endif //COMPONENTCLIPBOARD_H
