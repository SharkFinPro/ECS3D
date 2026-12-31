#ifndef RENDERSCENECACHE_H
#define RENDERSCENECACHE_H

#include "RenderComponents.h"
#include <uuid.h>
#include <algorithm>
#include <cstdint>
#include <optional>
#include <vector>

class ObjectManager;

// What gatherRenderComponents returns for every object of one ObjectManager, gathered again only when the objects
// or their components change. Call refresh at the start of each frame's traversal; an entry points into the scene,
// so none is to be kept across it.
class RenderSceneCache {
public:
  struct Entry {
    const Object* object;
    // Without a preview; read through previewed() where a preview applies.
    RenderComponents components;
    // Copied here so the per-frame traversal reads it without loading the object. A write of it notes a structure
    // change, which gathers the entries again.
    uuids::uuid uuid;

    // An earlier entry has the same uuid (only a hand-edited project does that), so both draw one render object.
    bool repeatsUuid = false;

    // The transforms getWorldUpdateID walks to from the object, nearest first, as a range of the cache's list.
    uint32_t firstAncestor = 0;
    uint32_t ancestorCount = 0;
  };

  // What TransformPushGate compares for these components, which are the entry's own or its previewed ones:
  // RenderComponents::transformPushID, read from the ancestors' transforms without walking the objects.
  [[nodiscard]] uint64_t transformPushID(const Entry& entry, const RenderComponents& shown) const
  {
    constexpr uint64_t previewBit = uint64_t{1} << 63;

    uint64_t worldID = shown.transform->getLocalUpdateID();

    for (uint32_t i = 0; i < entry.ancestorCount; ++i)
    {
      worldID = std::max(worldID, m_ancestorTransforms[entry.firstAncestor + i]->getLocalUpdateID());
    }

    return worldID | (shown.previewedTransform ? previewBit : 0);
  }

  void refresh(const ObjectManager& objectManager);

  // The index of the entry whose object has this Object::getListOrder.
  [[nodiscard]] std::optional<uint32_t> indexOf(const uint64_t listOrder) const
  {
    const auto found = std::ranges::lower_bound(m_listOrders, listOrder);

    if (found == m_listOrders.end() || *found != listOrder)
    {
      return std::nullopt;
    }

    return static_cast<uint32_t>(found - m_listOrders.begin());
  }

  // In getAllObjects() order.
  [[nodiscard]] const std::vector<Entry>& entries() const { return m_entries; }

  // Indices into entries(), ascending, of those with each component.
  [[nodiscard]] const std::vector<uint32_t>& lights() const { return m_lights; }
  [[nodiscard]] const std::vector<uint32_t>& particleEmitters() const { return m_particleEmitters; }
  [[nodiscard]] const std::vector<uint32_t>& terrains() const { return m_terrains; }

  // Indices into entries(), ascending, of those that repeat an earlier entry's uuid.
  [[nodiscard]] const std::vector<uint32_t>& repeatedUuids() const { return m_repeatedUuids; }

  // The first entry with an Environment, or null.
  [[nodiscard]] const Entry* firstEnvironment() const;

  // entry's components with the preview's in place of those it changed; storage holds them when it changed any.
  // A preview never adds a component, so the index lists hold for it too.
  [[nodiscard]] static const RenderComponents& previewed(const Entry& entry, const ScenePreviewOverlay* preview,
                                                         RenderComponents& storage)
  {
    if (!preview || preview->empty())
    {
      return entry.components;
    }

    storage = entry.components;
    applyPreview(*entry.object, *preview, storage);

    return storage;
  }

  [[nodiscard]] uint64_t rebuildCount() const { return m_rebuildCount; }

private:
  void rebuild(const ObjectManager& objectManager);

  std::vector<Entry> m_entries;
  // By entry, ascending as getAllObjects() is.
  std::vector<uint64_t> m_listOrders;
  std::vector<const Transform*> m_ancestorTransforms;
  std::vector<uint32_t> m_lights;
  std::vector<uint32_t> m_particleEmitters;
  std::vector<uint32_t> m_terrains;
  std::vector<uint32_t> m_repeatedUuids;
  int64_t m_environment = -1;

  const ObjectManager* m_objectManager = nullptr;
  uint64_t m_structureRevision = 0;
  uint64_t m_componentRevision = 0;
  uint64_t m_rebuildCount = 0;
};

#endif //RENDERSCENECACHE_H
