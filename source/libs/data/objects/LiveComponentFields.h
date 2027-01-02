#ifndef LIVECOMPONENTFIELDS_H
#define LIVECOMPONENTFIELDS_H

#include "components/Component.h"
#include <nlohmann/json.hpp>
#include <memory>
#include <string>
#include <utility>
#include <vector>

class ComponentRegistry;

// Reads and writes single fields of a live component by their serialize() keys. Script components are refused,
// since their values live in the script instance.
namespace liveComponentFields {
  struct Field {
    std::string name;
    nlohmann::json value;
  };

  using Values = std::vector<std::pair<std::string, nlohmann::json>>;

  // The live values in serialize() form; an empty object for a Script or an unregistered kind.
  [[nodiscard]] nlohmann::json values(const Component& component, const ComponentRegistry& registry);

  // The fields that can be animated: numbers, bools, strings and arrays of 2 to 4 numbers.
  [[nodiscard]] std::vector<Field> list(const Component& component, const ComponentRegistry& registry);

  // Writes to components of one kind. A collider with a mesh or hull is rebuilt whole, which is slow.
  class Writer {
  public:
    Writer(const Component& kind, const ComponentRegistry& registry);

    // Writes the values into the live component and returns whether it changed. A value that cannot be
    // written is skipped and named in `problem`. A stopped component is written as loadFromJSON writes it.
    bool write(Component& live, const Values& values, std::string* problem = nullptr);

  private:
    ComponentType m_kind;
    std::shared_ptr<Component> m_scratch;
  };
}

#endif //LIVECOMPONENTFIELDS_H
