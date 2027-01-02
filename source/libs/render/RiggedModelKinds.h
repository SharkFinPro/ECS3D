#ifndef RIGGEDMODELKINDS_H
#define RIGGEDMODELKINDS_H

#include <assets/AnimationAssets.h>
#include <assets/AssetRegistry.h>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
#include <uuid.h>

// Null for a model that is not a rig: one without a skeleton record.
[[nodiscard]] inline std::shared_ptr<const SkeletonAsset> rigSkeletonRecord(const AssetRegistry& assets,
                                                                            const uuids::uuid& model)
{
  const auto skeleton = skeletonForModel(assets, model);

  return skeleton ? assets.skeleton(*skeleton) : nullptr;
}

// Whether an object drawn as one kind has to be replaced, its model being of the other now.
[[nodiscard]] inline bool isOutdatedKind(const bool drawnAsRig, const bool modelIsRig)
{
  return drawnAsRig != modelIsRig;
}

// Whether a file read as one kind is still of use; otherwise it is read again as the model's.
[[nodiscard]] inline bool readMatchesKind(const bool readAsRig, const bool modelIsRig)
{
  return readAsRig == modelIsRig;
}

// Drops the failures to load a rig of models that are none any more. A failure's key is its model's uuid.
template <typename Failure>
void keepRigFailures(std::vector<Failure>& failures, const AssetRegistry& assets)
{
  std::erase_if(failures, [&assets](const Failure& failure) {
    const auto model = uuids::uuid::from_string(failure.key);

    return !model || !rigSkeletonRecord(assets, *model);
  });
}

// Which models are rigs. The lookup hashes a name, so each model is asked once, and again only after the registry
// changed.
class RiggedModelKinds {
public:
  using Lookup = std::function<std::shared_ptr<const SkeletonAsset>(const uuids::uuid&)>;

  explicit RiggedModelKinds(Lookup lookup) : m_lookup(std::move(lookup)) {}

  // The skeleton record of a rig, else null.
  [[nodiscard]] const std::shared_ptr<const SkeletonAsset>& skeletonOf(const uuids::uuid& model)
  {
    if (const auto it = m_known.find(model); it != m_known.end())
    {
      return it->second;
    }

    return m_known.emplace(model, m_lookup(model)).first->second;
  }

  [[nodiscard]] bool isCurrent(const std::size_t registryVersion) const
  {
    return m_version == registryVersion;
  }

  // Asks again for the known models after a change of the version. Returns those whose kind or skeleton record
  // changed, good until the next call.
  std::span<const uuids::uuid> refresh(const std::size_t registryVersion)
  {
    m_changed.clear();

    if (isCurrent(registryVersion))
    {
      return m_changed;
    }

    m_version = registryVersion;

    for (auto& [model, skeleton] : m_known)
    {
      if (auto found = m_lookup(model); found != skeleton)
      {
        skeleton = std::move(found);
        m_changed.push_back(model);
      }
    }

    return m_changed;
  }

  void clear()
  {
    m_known.clear();
    m_changed.clear();
    m_version.reset();
  }

private:
  Lookup m_lookup;
  std::unordered_map<uuids::uuid, std::shared_ptr<const SkeletonAsset>> m_known;
  std::vector<uuids::uuid> m_changed;
  std::optional<std::size_t> m_version;
};

#endif //RIGGEDMODELKINDS_H
