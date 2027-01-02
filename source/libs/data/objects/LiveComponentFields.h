#ifndef LIVECOMPONENTFIELDS_H
#define LIVECOMPONENTFIELDS_H

#include <nlohmann/json.hpp>
#include <string>
#include <vector>

class Component;
class ComponentRegistry;

// Reads single fields of a live component by their serialize() keys. A Script's fields are not read here, since
// their values live in the script instance.
namespace liveComponentFields {
  struct Field {
    std::string name;
    nlohmann::json value;
  };

  // The live values in serialize() form; an empty object for a Script or an unregistered kind.
  [[nodiscard]] nlohmann::json values(const Component& component, const ComponentRegistry& registry);

  // The fields that can be animated: numbers, bools, strings and arrays of 2 to 4 numbers.
  [[nodiscard]] std::vector<Field> list(const Component& component, const ComponentRegistry& registry);
}

#endif //LIVECOMPONENTFIELDS_H
