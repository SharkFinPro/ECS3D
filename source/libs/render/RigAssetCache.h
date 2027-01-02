#ifndef RIGASSETCACHE_H
#define RIGASSETCACHE_H

#include "AnimationPose.h"
#include "FrameBudget.h"
#include "RiggedModelKinds.h"
#include "SharedAssetLoads.h"
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>
#include <uuid.h>

namespace vke {
  class RiggedModel;
  class RiggedObject;
  class VulkanEngine;
  struct RiggedModelFile;
}

class Animator;
class AssetRegistry;

// GpuAssetCache's half for rigged models: which models are rigs, what was loaded of them and how they are posed.
class RigAssetCache {
public:
  using Failure = SharedAssetLoads<vke::RiggedModel>::Failure;

  // Loads are charged to budget.
  RigAssetCache(std::shared_ptr<vke::VulkanEngine> renderer, const AssetRegistry* assetRegistry, FrameBudget& budget);

  // Any thread. Throws for a file that cannot be read.
  [[nodiscard]] static vke::RiggedModelFile read(const std::string& path);

  [[nodiscard]] bool isRig(const uuids::uuid& model);

  // Once per frame. Returns the models whose kind or skeleton record changed, good until the next call.
  std::span<const uuids::uuid> followRegistry();

  // Whether the model was loaded or failed to.
  [[nodiscard]] bool wasLoaded(const uuids::uuid& model) const;

  // Loads the file that readFile returns, once per model. Null for one that fails, which is logged once.
  std::shared_ptr<vke::RiggedModel> load(const uuids::uuid& model, const std::string& label,
                                         const std::function<vke::RiggedModelFile()>& readFile);

  // Poses object, of the loaded model. Different objects may be posed at once, while nothing else uses the cache.
  void pose(const uuids::uuid& model, vke::RiggedObject& object, RigPlayback& playback, const AnimationFrame& frame,
            Animator* animator);

  // Of the models that are rigs now.
  [[nodiscard]] std::vector<Failure> failures() const;

  // Releases the loaded models and forgets everything else.
  void clear();

private:
  std::shared_ptr<vke::VulkanEngine> m_renderer;
  const AssetRegistry* m_assetRegistry;
  FrameBudget& m_budget;

  RiggedModelKinds m_kinds;
  // Keyed by model uuid.
  SharedAssetLoads<vke::RiggedModel> m_models;
  std::unordered_map<uuids::uuid, RigSkeleton> m_skeletons;
  ClipBindings m_bindings;
};

#endif //RIGASSETCACHE_H
