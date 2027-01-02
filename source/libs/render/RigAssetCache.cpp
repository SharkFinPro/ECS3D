#include "RigAssetCache.h"
#include <assets/AssetRegistry.h>
#include <Log.h>
#include <VulkanEngine/VulkanEngine.h>
#include <VulkanEngine/components/assets/AssetManager.h>
#include <VulkanEngine/components/assets/objects/RiggedModel.h>
#include <VulkanEngine/components/assets/objects/RiggedModelFile.h>
#include <VulkanEngine/components/assets/objects/RiggedObject.h>
#include <glm/gtc/quaternion.hpp>
#include <utility>

RigAssetCache::RigAssetCache(std::shared_ptr<vke::VulkanEngine> renderer, const AssetRegistry* assetRegistry,
                             FrameBudget& budget)
  : m_renderer(std::move(renderer)), m_assetRegistry(assetRegistry), m_budget(budget),
    m_kinds([assetRegistry](const uuids::uuid& model) { return rigSkeletonRecord(*assetRegistry, model); })
{}

// Read as the editor reads a rig to import it, so that the bones are the skeleton's.
vke::RiggedModelFile RigAssetCache::read(const std::string& path)
{
  return vke::readRiggedModelFile(path.c_str(), glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
}

bool RigAssetCache::isRig(const uuids::uuid& model)
{
  return m_kinds.skeletonOf(model) != nullptr;
}

std::span<const uuids::uuid> RigAssetCache::followRegistry()
{
  const auto version = m_assetRegistry->getVersion();
  if (m_kinds.isCurrent(version))
  {
    return {};
  }

  // A playback keeps its own binding meanwhile.
  m_bindings.clear();

  const auto changed = m_kinds.refresh(version);

  for (const auto& model : changed)
  {
    const auto it = m_skeletons.find(model);
    if (it != m_skeletons.end())
    {
      const auto loaded = m_models.find(uuids::to_string(model));
      it->second = matchRigSkeleton(m_kinds.skeletonOf(model), loaded->getBones());
    }
  }

  return changed;
}

bool RigAssetCache::wasLoaded(const uuids::uuid& model) const
{
  return m_models.has(uuids::to_string(model));
}

std::shared_ptr<vke::RiggedModel> RigAssetCache::load(const uuids::uuid& model, const std::string& label,
                                                      const std::function<vke::RiggedModelFile()>& readFile)
{
  const auto upload = [this, &model, &label, &readFile] {
    auto file = readFile();

    for (const auto& warning : file.warnings)
    {
      Log::warn(LogCategory::assets, "Rigged model " + label + ": " + warning);
    }
    // The engine would print them again.
    file.warnings.clear();

    auto loaded = m_renderer->getAssetManager()->loadRiggedModel(std::move(file));

    m_skeletons.insert_or_assign(model, matchRigSkeleton(m_kinds.skeletonOf(model), loaded->getBones()));

    return loaded;
  };

  return m_models.get(uuids::to_string(model), label, [this, &upload] { return m_budget.run(upload); });
}

void RigAssetCache::pose(const uuids::uuid& model, vke::RiggedObject& object, RigPlayback& playback,
                         const AnimationFrame& frame, Animator* animator)
{
  const auto it = m_skeletons.find(model);
  if (it == m_skeletons.end())
  {
    return;
  }

  playback.update(frame, animator, *m_assetRegistry, m_bindings, it->second, object.getRiggedModel()->getBones());
  object.setPose(playback.pose());
}

std::vector<RigAssetCache::Failure> RigAssetCache::failures() const
{
  auto failures = m_models.failures();
  keepRigFailures(failures, *m_assetRegistry);

  return failures;
}

void RigAssetCache::clear()
{
  const auto assetManager = m_renderer->getAssetManager();
  m_models.drain([&assetManager](std::shared_ptr<vke::RiggedModel> model) { assetManager->release(std::move(model)); });
  m_skeletons.clear();
  m_bindings.clear();
  m_kinds.clear();
}
