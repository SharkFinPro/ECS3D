#ifndef ATTACHEDSCRIPTS_H
#define ATTACHEDSCRIPTS_H

#include "ScriptRuntime.h"
#include <algorithm>
#include <string>
#include <unordered_map>
#include <uuid.h>

// The set of (uuid, class) pairs that have a live managed instance, indexed by uuid so a hot path can
// ask "does this object have any attached script" without scanning. Pure bookkeeping, no CLR.
class AttachedScripts {
public:
  struct Instance {
    ScriptInstanceHandle handle = 0;
    bool started = false;
  };

  // Returns false (and changes nothing) when the pair is already attached.
  bool attach(const uuids::uuid& uuid, const std::string& className, ScriptInstanceHandle handle = 0);

  // Returns false (and changes nothing) when the pair is not attached.
  bool detach(const uuids::uuid& uuid, const std::string& className);

  void clear();

  [[nodiscard]] bool isAttached(const uuids::uuid& uuid, const std::string& className) const;

  // nullptr when the pair is not attached. Stays valid until the pair is detached.
  [[nodiscard]] Instance* instanceOf(const uuids::uuid& uuid, const std::string& className);

  [[nodiscard]] const Instance* instanceOf(const uuids::uuid& uuid, const std::string& className) const;

  // True when any instance attached to the object matches.
  template <typename Predicate>
  [[nodiscard]] bool anyInstanceOf(const uuids::uuid& uuid, Predicate&& matches) const
  {
    const auto classes = m_classesByUUID.find(uuid);
    return classes != m_classesByUUID.end() &&
           std::ranges::any_of(classes->second, [&matches](const auto& entry) { return matches(entry.second); });
  }

  [[nodiscard]] bool hasAnyAttached(const uuids::uuid& uuid) const;

  [[nodiscard]] bool empty() const;

private:
  std::unordered_map<uuids::uuid, std::unordered_map<std::string, Instance>> m_classesByUUID;
};

#endif //ATTACHEDSCRIPTS_H
