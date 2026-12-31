#ifndef STOREDCOMPONENT_H
#define STOREDCOMPONENT_H

#include <nlohmann/json.hpp>
#include <memory>
#include <string>

namespace edits {

// A Component::serialize() blob as history keeps one. A static mesh's "mesh" text, megabytes for a large model, is
// held once however many commands keep the same text.
class StoredComponent {
public:
  StoredComponent() = default;

  explicit StoredComponent(const nlohmann::json& component);

  // The blob as it was given.
  [[nodiscard]] nlohmann::json json() const;

  // The blob without its mesh text.
  [[nodiscard]] const nlohmann::json& fields() const { return m_fields; }

  // Null when the blob has none.
  [[nodiscard]] const std::shared_ptr<const std::string>& meshText() const { return m_mesh; }

  // Equal texts are one object, so comparing the pointers compares them.
  friend bool operator==(const StoredComponent&, const StoredComponent&) = default;

private:
  nlohmann::json m_fields;
  std::shared_ptr<const std::string> m_mesh;
};

}

#endif //STOREDCOMPONENT_H
