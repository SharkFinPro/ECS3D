#ifndef RENDERSCENECACHE_H
#define RENDERSCENECACHE_H

#include "RenderComponents.h"
#include <cstdint>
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
  };

  void refresh(const ObjectManager& objectManager);

  // In getAllObjects() order.
  [[nodiscard]] const std::vector<Entry>& entries() const { return m_entries; }

  // Indices into entries(), ascending, of those with each component.
  [[nodiscard]] const std::vector<uint32_t>& lights() const { return m_lights; }
  [[nodiscard]] const std::vector<uint32_t>& particleEmitters() const { return m_particleEmitters; }
  [[nodiscard]] const std::vector<uint32_t>& terrains() const { return m_terrains; }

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
  std::vector<uint32_t> m_lights;
  std::vector<uint32_t> m_particleEmitters;
  std::vector<uint32_t> m_terrains;
  int64_t m_environment = -1;

  const ObjectManager* m_objectManager = nullptr;
  uint64_t m_structureRevision = 0;
  uint64_t m_componentRevision = 0;
  uint64_t m_rebuildCount = 0;
};

#endif //RENDERSCENECACHE_H
