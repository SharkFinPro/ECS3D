#ifndef COMPONENTFIELDREADER_H
#define COMPONENTFIELDREADER_H

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <nlohmann/json_fwd.hpp>
#include <uuid.h>
#include <cstdint>
#include <optional>

class Component;

// How components read fields. A non-finite float saves as json null, which must neither be stored nor stop
// the project from loading.
namespace componentField {
  // What a value that is neither a number nor null does: converts or throws as json does, or is skipped.
  enum class NonNumber {
    converted,
    skipped
  };

  // All return `current` for null or a number outside float's range, and log a warning naming the field.
  [[nodiscard]] float readFloat(const Component& component, const nlohmann::json& value, const char* field,
                                float current, NonNumber nonNumber = NonNumber::converted);

  [[nodiscard]] glm::vec2 readVec2(const Component& component, const nlohmann::json& value, const char* field,
                                   const glm::vec2& current, NonNumber nonNumber = NonNumber::converted);

  [[nodiscard]] glm::vec3 readVec3(const Component& component, const nlohmann::json& value, const char* field,
                                   const glm::vec3& current, NonNumber nonNumber = NonNumber::converted);

  // The optional readers return nullopt for an absent key. `owner` starts the refusal message.

  // A value that is not a number is skipped and yields `current`.
  [[nodiscard]] std::optional<float> readOptionalFloat(const Component& component, const nlohmann::json& data,
                                                       const char* key, float current);

  // Throws RefusedPayload for a value that is not a bool.
  [[nodiscard]] std::optional<bool> readBool(const char* owner, const nlohmann::json& data, const char* key);

  // An empty string is nil. Throws RefusedPayload for anything else that is not a uuid.
  [[nodiscard]] std::optional<uuids::uuid> readUuid(const char* owner, const nlohmann::json& data, const char* key);

  // Throws RefusedPayload for a "restartSequence" that is not a uint32.
  [[nodiscard]] std::optional<std::uint32_t> readRestartSequence(const char* owner, const nlohmann::json& data);

  void warnNotFinite(const Component& component, const char* field);

  // For unpack: throws RefusedPayload(refusal) when the value is not finite.
  void requireFinite(float value, const char* refusal);

  void requireFinite(const glm::vec2& value, const char* refusal);

  void requireFinite(const glm::vec3& value, const char* refusal);
}

#endif //COMPONENTFIELDREADER_H
