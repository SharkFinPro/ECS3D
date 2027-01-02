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
inline constexpr std::array<ProjectAssetList, 12> projectAssetLists{{
  { "models", AssetType::Model }, { "textures", AssetType::Texture }, { "audio", AssetType::Audio },
  { "terrains", AssetType::Terrain }, { "scripts", AssetType::Script }, { "prefabs", AssetType::Prefab },
  { "particleEffects", AssetType::ParticleEffect }, { "physicsMaterials", AssetType::PhysicsMaterial },
  { "skeletons", AssetType::Skeleton }, { "animationClips", AssetType::AnimationClip },
  { "ragdolls", AssetType::Ragdoll }, { "blendSpaces", AssetType::BlendSpace }
}};

// The loader keeps one script record per class. True for a record it drops because an earlier one has the class.
[[nodiscard]] bool isRepeatedScriptClass(const nlohmann::json& record, std::set<std::string>& classes);

// Says what is wrong with the asset records of a project, their bodies included.
class ProjectAssetChecker {
public:
  // uuidsReplaced: a prefab body needs no usable uuids, as a spawned copy gets new ones.
  ProjectAssetChecker(std::shared_ptr<ComponentRegistry> componentRegistry, bool uuidsReplaced);

  [[nodiscard]] ProjectProblems check(const nlohmann::json& assets);

private:
  std::shared_ptr<ComponentRegistry> m_componentRegistry;
  bool m_uuidsReplaced;
  ProjectProblems m_problems;
  std::unordered_set<uuids::uuid> m_ids;
  std::set<std::string> m_names;
  std::set<std::string> m_scriptClasses;
  AssetRegistry m_skeletons;   // the sound skeleton records seen so far, which a clip or ragdoll needs

  void error(const std::string& path, const std::string& message);

  void collectSceneIds(const nlohmann::json& assets);

  void checkSceneNames(const nlohmann::json& assets);

  void checkRecord(const std::string& list, const nlohmann::json& record, const std::string& path);

  void checkUuid(const std::string& list, const nlohmann::json& record, const std::string& path);

  void checkName(const std::string& list, const nlohmann::json& record, const std::string& path);

  void checkAnimationRecord(const std::string& list, const nlohmann::json& record, const std::string& path);

  void warnMissingBones(const RagdollAsset& ragdoll, const std::string& path);

  void checkBody(const std::string& list, const nlohmann::json& body, const std::string& path);

  void checkEffectBody(const nlohmann::json& body, const std::string& path);

  void checkMaterialBody(const nlohmann::json& body, const std::string& path);
};

#endif //PROJECTASSETCHECKER_H
