#ifndef COMPONENTFIELDREADER_H
#define COMPONENTFIELDREADER_H

#include <glm/vec3.hpp>
#include <nlohmann/json_fwd.hpp>

class Component;

// How components read float and vec3 fields. A non-finite float saves as json null, which must neither be
// stored nor stop the project from loading.
namespace componentField {
  // What a value that is neither a number nor null does: converts or throws as json does, or is skipped.
  enum class NonNumber {
    converted,
    skipped
  };

  // Both return `current` for null or a number outside float's range, and log a warning naming the field.
  [[nodiscard]] float readFloat(const Component& component, const nlohmann::json& value, const char* field,
                                float current, NonNumber nonNumber = NonNumber::converted);

  [[nodiscard]] glm::vec3 readVec3(const Component& component, const nlohmann::json& value, const char* field,
                                   const glm::vec3& current, NonNumber nonNumber = NonNumber::converted);

  void warnNotFinite(const Component& component, const char* field);

  // For unpack: throws RefusedPayload(refusal) when the value is not finite.
  void requireFinite(float value, const char* refusal);

  void requireFinite(const glm::vec3& value, const char* refusal);
}

#endif //COMPONENTFIELDREADER_H
