#ifndef PARTICLEEFFECTEDITS_H
#define PARTICLEEFFECTEDITS_H

#include <nlohmann/json.hpp>
#include <particles/ParticleEffect.h>
#include <algorithm>
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <uuid.h>

// The decisions behind editing a particle effect asset in place, without any drawing: the working copy, which
// record it belongs to, and when an edit reaches the history and the network.
//
// Like a prefab body, an effect update is an addAsset that makes the server re-snapshot the whole project, so a
// slider drag must not send per frame. Each edit previews at once (a local registry update only, so the viewport
// follows the drag) and the commit - one history entry plus the send - waits until no widget is active or the
// selection changes. The body at the start of the pending change is the history entry's "before".
class ParticleEffectEdits {
public:
  using PreviewCallback = std::function<void(const uuids::uuid& assetUUID, const std::string& name,
                                             const std::string& body)>;
  using CommitCallback = std::function<void(const uuids::uuid& assetUUID, const std::string& name,
                                            const std::string& before, const std::string& after)>;

  void setPreviewCallback(PreviewCallback callback)
  {
    m_preview = std::move(callback);
  }

  void setCommitCallback(CommitCallback callback)
  {
    m_commit = std::move(callback);
  }

  // Moves to the record being shown. Another record settles the pending change first. The working copy is rebuilt
  // only when the body differs from the one last synced (so the echo of our own commit does not discard it) and
  // never while a change is pending. A body that does not load leaves no working copy. Returns whether it rebuilt.
  bool select(const uuids::uuid& assetUUID, const std::string& name, const std::string& body)
  {
    if (assetUUID != m_uuid)
    {
      settle();
      m_uuid = assetUUID;
      m_syncedBody.reset();
      m_effect.reset();
    }

    if (m_pending)
    {
      return false;
    }

    m_name = name;

    if (m_syncedBody && *m_syncedBody == body)
    {
      return false;
    }

    m_syncedBody = body;
    m_effect.reset();

    const auto parsed = nlohmann::json::parse(body, nullptr, false);
    if (parsed.is_discarded())
    {
      return false;
    }

    m_effect = ParticleEffect::loadFromJSON(parsed, nullptr);
    clampSelectedLayer();

    return m_effect.has_value();
  }

  [[nodiscard]] ParticleEffect* effect()
  {
    return m_effect ? &*m_effect : nullptr;
  }

  [[nodiscard]] const ParticleEffect* effect() const
  {
    return m_effect ? &*m_effect : nullptr;
  }

  [[nodiscard]] ParticleLayer* selectedLayer()
  {
    return m_effect ? &m_effect->layers[m_selectedLayer] : nullptr;
  }

  [[nodiscard]] size_t selectedLayerIndex() const
  {
    return m_selectedLayer;
  }

  void selectLayer(const size_t index)
  {
    m_selectedLayer = index;
    clampSelectedLayer();
  }

  [[nodiscard]] bool hasPendingChange() const
  {
    return m_pending;
  }

  // The working copy was mutated: previews the new body and holds the commit.
  void edited()
  {
    if (!m_effect || !m_syncedBody)
    {
      return;
    }

    if (!m_pending)
    {
      m_before = *m_syncedBody;
      m_pending = true;
    }

    m_after = m_effect->serialize().dump();

    if (m_preview)
    {
      m_preview(m_uuid, m_name, m_after);
    }
  }

  // Once the inspector's display returned: commits a pending change when no widget is active.
  void endFrame(const bool anyItemActive)
  {
    if (!anyItemActive)
    {
      settle();
    }
  }

  // Commits what is pending against the record it was made on, before that record is swapped or stops being
  // drawn. A change that ended where it began commits nothing.
  void settle()
  {
    if (!m_pending)
    {
      return;
    }

    m_pending = false;
    m_syncedBody = m_after;

    if (m_before != m_after && m_commit)
    {
      m_commit(m_uuid, m_name, m_before, m_after);
    }
  }

  // Each layer operation returns whether it changed anything, selects what the user is following and previews.
  bool addLayer()
  {
    if (!m_effect || m_effect->layers.size() >= ParticleEffect::maxLayers)
    {
      return false;
    }

    ParticleLayer layer;
    layer.name = uniqueLayerName();
    m_effect->layers.push_back(std::move(layer));
    m_selectedLayer = m_effect->layers.size() - 1;
    edited();

    return true;
  }

  bool removeLayer(const size_t index)
  {
    if (!m_effect || m_effect->layers.size() <= 1 || index >= m_effect->layers.size())
    {
      return false;
    }

    m_effect->layers.erase(m_effect->layers.begin() + static_cast<std::ptrdiff_t>(index));

    if (m_selectedLayer > index)
    {
      --m_selectedLayer;
    }

    clampSelectedLayer();
    edited();

    return true;
  }

  // Refuses a blank name and one that is unchanged once cut to the length the format keeps.
  bool renameLayer(const size_t index, std::string name)
  {
    if (!m_effect || index >= m_effect->layers.size())
    {
      return false;
    }

    truncateName(name);

    auto& layer = m_effect->layers[index];
    if (name.empty() || name == layer.name)
    {
      return false;
    }

    layer.name = std::move(name);
    edited();

    return true;
  }

  // delta is -1 (up) or +1 (down); a move past either end does nothing.
  bool moveLayer(const size_t index, const int delta)
  {
    if (!m_effect || index >= m_effect->layers.size() || (delta != -1 && delta != 1))
    {
      return false;
    }

    const bool up = delta < 0;
    if ((up && index == 0) || (!up && index + 1 == m_effect->layers.size()))
    {
      return false;
    }

    const size_t other = up ? index - 1 : index + 1;
    std::swap(m_effect->layers[index], m_effect->layers[other]);

    if (m_selectedLayer == index)
    {
      m_selectedLayer = other;
    }
    else if (m_selectedLayer == other)
    {
      m_selectedLayer = index;
    }

    edited();

    return true;
  }

  // Cuts to ParticleLayer::maxNameLength bytes without splitting a UTF-8 sequence.
  static void truncateName(std::string& name)
  {
    if (name.size() <= ParticleLayer::maxNameLength)
    {
      return;
    }

    size_t cut = ParticleLayer::maxNameLength;
    while (cut > 0 && (static_cast<unsigned char>(name[cut]) & 0xC0) == 0x80)
    {
      --cut;
    }

    name.resize(cut);
  }

private:
  PreviewCallback m_preview;
  CommitCallback m_commit;

  uuids::uuid m_uuid{};
  std::string m_name;
  std::optional<ParticleEffect> m_effect;
  std::optional<std::string> m_syncedBody;
  std::string m_before;
  std::string m_after;
  bool m_pending = false;
  size_t m_selectedLayer = 0;

  void clampSelectedLayer()
  {
    if (m_effect)
    {
      m_selectedLayer = std::min(m_selectedLayer, m_effect->layers.size() - 1);
    }
    else
    {
      m_selectedLayer = 0;
    }
  }

  [[nodiscard]] std::string uniqueLayerName() const
  {
    const auto taken = [this](const std::string& name) {
      return std::ranges::any_of(m_effect->layers, [&](const ParticleLayer& layer) { return layer.name == name; });
    };

    for (size_t n = m_effect->layers.size() + 1;; ++n)
    {
      std::string candidate = "Layer " + std::to_string(n);
      if (!taken(candidate))
      {
        return candidate;
      }
    }
  }
};

#endif //PARTICLEEFFECTEDITS_H
