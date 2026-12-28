#ifndef PROJECTASSETCHECKER_H
#define PROJECTASSETCHECKER_H

#include "ProjectSchema.h"
#include "assets/AssetRegistry.h"
#include <nlohmann/json_fwd.hpp>
#include <uuid.h>
#include <array>
#include <memory>
#include <set>
#include <string>
#include <unordered_set>

class ComponentRegistry;

struct ProjectAssetList {
  const char* key;
  AssetType type;
};

// The lists under "assets" that hold records; "scenes" is checked apart.
inline constexpr std::array<ProjectAssetList, 7> projectAssetLists{{
  { "models", AssetType::Model }, { "textures", AssetType::Texture }, { "audio", AssetType::Audio },
  { "terrains", AssetType::Terrain }, { "scripts", AssetType::Script }, { "prefabs", AssetType::Prefab },
  { "particleEffects", AssetType::ParticleEffect }
}};

// Says what is wrong with the asset records of a project, their prefab and particle effect bodies included.
class ProjectAssetChecker {
public:
  explicit ProjectAssetChecker(std::shared_ptr<ComponentRegistry> componentRegistry);

  [[nodiscard]] ProjectProblems check(const nlohmann::json& assets);

private:
  std::shared_ptr<ComponentRegistry> m_componentRegistry;
  ProjectProblems m_problems;
  std::unordered_set<uuids::uuid> m_ids;
  std::set<std::string> m_names;

  void error(const std::string& path, const std::string& message);

  void collectSceneIds(const nlohmann::json& assets);

  void checkRecord(const std::string& list, const nlohmann::json& record, const std::string& path);

  void checkUuid(const nlohmann::json& record, const std::string& path);

  void checkName(const std::string& list, const nlohmann::json& record, const std::string& path);

  void checkBody(const std::string& list, const nlohmann::json& body, const std::string& path);

  void checkEffectBody(const nlohmann::json& body, const std::string& path);
};

#endif //PROJECTASSETCHECKER_H
