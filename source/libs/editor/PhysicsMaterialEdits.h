#ifndef PHYSICSMATERIALEDITS_H
#define PHYSICSMATERIALEDITS_H

#include <assets/PhysicsMaterial.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <uuid.h>

// The decisions behind editing a physics material asset in place, without any drawing: the working copy, which
// record it belongs to, and when an edit reaches the history and the network. An update carries the whole body to
// every view, so a drag commits once, when no widget is active or another record is shown.
class PhysicsMaterialEdits {
public:
  using CommitCallback = std::function<void(const uuids::uuid& assetUUID, const std::string& name,
                                            const std::string& body)>;

  void setCommitCallback(CommitCallback callback)
  {
    m_commit = std::move(callback);
  }

  // Moves to the record being shown, settling the pending change of another one first. A body that changed
  // underneath (an undo, another editor) replaces the working copy unless a change is pending.
  void select(const uuids::uuid& assetUUID, const std::string& name, const std::string& body)
  {
    if (assetUUID != m_uuid)
    {
      settle();
      m_uuid = assetUUID;
      m_synced.reset();
    }

    if (m_pending)
    {
      return;
    }

    m_name = name;

    const auto parsed = nlohmann::json::parse(body, nullptr, false);
    m_synced = parsed.is_discarded() ? std::nullopt : PhysicsMaterial::loadFromJSON(parsed);
    m_working = m_synced;
  }

  // Null when the body does not load.
  [[nodiscard]] const PhysicsMaterial* material() const
  {
    return m_working ? &*m_working : nullptr;
  }

  // Holds a new value for the commit, clamped into what the asset accepts.
  void edited(const PhysicsMaterial& value)
  {
    if (!m_working)
    {
      return;
    }

    m_working->friction = std::clamp(value.friction, 0.0f, PhysicsMaterial::maxFriction);
    m_working->bounciness = std::clamp(value.bounciness, 0.0f, 1.0f);
    m_pending = true;
  }

  [[nodiscard]] bool hasPendingChange() const
  {
    return m_pending;
  }

  // Once the inspector's display returned: commits a pending change when no widget is active.
  void endFrame(const bool anyItemActive)
  {
    if (!anyItemActive)
    {
      settle();
    }
  }

  // A change that ended where it began commits nothing.
  void settle()
  {
    if (!m_pending)
    {
      return;
    }

    m_pending = false;

    if (m_working != m_synced && m_commit)
    {
      m_synced = m_working;
      m_commit(m_uuid, m_name, m_working->serialize().dump());
    }
  }

private:
  CommitCallback m_commit;

  uuids::uuid m_uuid{};
  std::string m_name;
  std::optional<PhysicsMaterial> m_synced;
  std::optional<PhysicsMaterial> m_working;
  bool m_pending = false;
};

#endif //PHYSICSMATERIALEDITS_H
