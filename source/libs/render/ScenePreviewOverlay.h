#ifndef SCENEPREVIEWOVERLAY_H
#define SCENEPREVIEWOVERLAY_H

#include <ScenePreviewWire.h>
#include <objects/components/Component.h>
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>
#include <uuid.h>

// The components a scene script preview changed, by object. Only drawing reads them: a preview never enters the
// replicated scene, which Save serializes and the drift checksum hashes. A held component's owner is whatever the
// last lookup set (applyPreview), so it means nothing outside that lookup.
class ScenePreviewOverlay {
public:
  // Each answer replaces the previous one as a whole.
  void replace(const std::vector<ScenePreviewChange>& changes)
  {
    m_components.clear();

    for (const auto& [objectUUID, component] : changes)
    {
      m_components[objectUUID].push_back(component);
    }

    ++m_revision;
  }

  void clear()
  {
    if (m_components.empty())
    {
      return;
    }

    m_components.clear();
    ++m_revision;
  }

  // Moves whenever what the overlay holds may have changed.
  [[nodiscard]] uint64_t revision() const
  {
    return m_revision;
  }

  [[nodiscard]] bool empty() const
  {
    return m_components.empty();
  }

  // Null when the preview changed nothing on the object.
  [[nodiscard]] const std::vector<std::shared_ptr<Component>>* find(const uuids::uuid& objectUUID) const
  {
    const auto found = m_components.find(objectUUID);

    return found == m_components.end() ? nullptr : &found->second;
  }

private:
  std::unordered_map<uuids::uuid, std::vector<std::shared_ptr<Component>>> m_components;
  uint64_t m_revision = 0;
};

#endif //SCENEPREVIEWOVERLAY_H
