#ifndef PROJECTCHECKER_H
#define PROJECTCHECKER_H

#include "ProjectSchema.h"
#include <nlohmann/json_fwd.hpp>
#include <uuid.h>
#include <cstddef>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

class ComponentRegistry;

// Says what is wrong with a project document. The expected keys and types of a component come
// from what its serializer writes for a default instance.
class ProjectChecker {
public:
  explicit ProjectChecker(std::shared_ptr<ComponentRegistry> componentRegistry);

  [[nodiscard]] ProjectProblems check(const nlohmann::json& document);

  // One object with its components, scripts and children, such as a prefab body. With uuidsReplaced a missing
  // or invalid uuid is only a warning.
  [[nodiscard]] ProjectProblems checkBody(const nlohmann::json& body, const std::string& path, bool uuidsReplaced);

private:
  std::shared_ptr<ComponentRegistry> m_componentRegistry;
  ProjectProblems m_problems;
  bool m_uuidsReplaced = false;
  std::unordered_set<uuids::uuid> m_sceneIds;
  // Of the scene being checked.
  std::unordered_set<uuids::uuid> m_objectIds;

  void error(const std::string& path, const std::string& message);

  // Reports missing and unknown keys. False when the value is not an object, so there is nothing to look into.
  [[nodiscard]] bool checkMembers(const nlohmann::json& value, const std::vector<std::string>& required,
                                  const std::vector<std::string>& optional, const std::string& path);

  // Reports a member of another type than the sample's. An absent member is left to checkMembers.
  void checkMember(const nlohmann::json& value, const char* key, const nlohmann::json& sample,
                   const std::string& path);

  // The named array, or an empty one when it is absent or (reported) something else.
  [[nodiscard]] const nlohmann::json& arrayAt(const nlohmann::json& value, const char* key, const std::string& path);

  void checkUniqueUuid(const nlohmann::json& value, std::unordered_set<uuids::uuid>& seen, const std::string& path);

  void checkTopLevel(const nlohmann::json& document);

  void checkLoads(const nlohmann::json& document);

  void checkScene(const nlohmann::json& scene, const std::string& path);

  void checkObject(const nlohmann::json& object, const std::string& path, std::size_t depth);

  void checkComponents(const nlohmann::json& components, const std::string& path);

  // The registry name the component is read as, or empty when it names none.
  [[nodiscard]] std::string componentName(const nlohmann::json& component, const std::string& path);

  // The loader takes either slot, so a name in the other one than a serializer uses is only a warning.
  void warnAboutSlot(const std::string& name, bool asCollider, const std::string& path);

  void checkComponent(const std::string& name, const nlohmann::json& component, const std::string& path);

  void checkUuidFields(const nlohmann::json& component, const nlohmann::json& sample, const std::string& path);

  void checkScripts(const nlohmann::json& scripts, const std::string& path);

  void checkScript(const nlohmann::json& script, const std::string& path, std::set<std::string>& classes);

  void checkScriptField(const nlohmann::json& field, const std::string& path);
  bool checkScriptDescriptor(const nlohmann::json& descriptor, const std::vector<std::string>& required,
                             const std::string& path, std::string_view deepest);
  bool checkScriptMembers(const nlohmann::json& members, const std::string& path);
  void checkScriptValue(const nlohmann::json& descriptor, const nlohmann::json& value, const std::string& path);
  void checkScriptList(const nlohmann::json& element, const nlohmann::json& value, const std::string& path);
  void checkScriptStruct(const nlohmann::json& descriptor, const nlohmann::json& value, const std::string& path);
};

#endif //PROJECTCHECKER_H
