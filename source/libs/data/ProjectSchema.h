#ifndef PROJECTSCHEMA_H
#define PROJECTSCHEMA_H

#include <nlohmann/json_fwd.hpp>
#include <uuid.h>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

struct ProjectProblem {
  std::string path;
  std::string message;
  // A warning is something the engine loads anyway, such as a reference to nothing.
  bool warning = false;
};

using ProjectProblems = std::vector<ProjectProblem>;

// Compares JSON with a sample that a serializer wrote: the sample's keys are the known keys and its value
// types are the expected types. An empty array or a null in the sample accepts anything.
namespace projectSchema {
  [[nodiscard]] std::string childPath(const std::string& path, const std::string& key);

  [[nodiscard]] std::string itemPath(const std::string& path, std::size_t index);

  // The known key a misspelling most likely means, or empty when none is near.
  [[nodiscard]] std::string suggestKey(const std::string& key, const std::vector<std::string>& known);

  void reportUnknownKeys(const nlohmann::json& value, const std::vector<std::string>& known,
                         const std::string& path, ProjectProblems& problems);

  [[nodiscard]] std::optional<uuids::uuid> uuidOf(const nlohmann::json& value);

  // Unknown keys at every depth, without judging types.
  void checkKeys(const nlohmann::json& value, const nlohmann::json& sample, const std::string& path,
                 ProjectProblems& problems);

  // Unknown keys and wrong types at every depth.
  void checkShape(const nlohmann::json& value, const nlohmann::json& sample, const std::string& path,
                  ProjectProblems& problems);

  // A value as a message shows it: an array or an object by its kind, a long string cut short.
  [[nodiscard]] std::string describe(const nlohmann::json& value);

  [[nodiscard]] std::vector<std::string> keysOf(const nlohmann::json& object);
}

#endif //PROJECTSCHEMA_H
