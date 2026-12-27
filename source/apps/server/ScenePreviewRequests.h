#ifndef SCENEPREVIEWREQUESTS_H
#define SCENEPREVIEWREQUESTS_H

#include <ScenePreviewWire.h>
#include <chrono>
#include <cstdint>
#include <map>
#include <optional>
#include <utility>
#include <vector>

// The scene script preview each connection keeps up to date, at most one each, and which of them are due a run.
class ScenePreviewRequests {
public:
  using TimePoint = std::chrono::steady_clock::time_point;
  using Held = std::pair<int32_t, ScenePreviewRequest>;

  // Replaces the connection's preview, or with `on` false stops it. Only a new or changed one becomes due.
  void apply(const int32_t connId, const ScenePreviewRequest& request)
  {
    if (!request.on)
    {
      stop(connId);
      return;
    }

    auto& entry = m_entries[connId];
    const bool unchanged = entry.request && entry.request->scene == request.scene
      && entry.request->className == request.className && entry.request->time == request.time;

    entry.due = entry.due || !unchanged;
    entry.request = request;
  }

  // Keeps when the connection's preview last ran, so stopping and asking again does not run it sooner.
  void stop(const int32_t connId)
  {
    if (const auto entry = m_entries.find(connId); entry != m_entries.end())
    {
      entry->second.request.reset();
      entry->second.due = false;
    }
  }

  void forget(const int32_t connId)
  {
    m_entries.erase(connId);
  }

  void markAllDue()
  {
    for (auto& [connId, entry] : m_entries)
    {
      entry.due = entry.request.has_value();
    }
  }

  // For a view that was rebuilt. Nothing without a held request.
  void markDue(const int32_t connId)
  {
    if (const auto entry = m_entries.find(connId); entry != m_entries.end())
    {
      entry->second.due = entry->second.request.has_value();
    }
  }

  // True for the first failure since the connection's last success, the one to log.
  [[nodiscard]] bool noteFailure(const int32_t connId)
  {
    return !std::exchange(m_entries[connId].failing, true);
  }

  void noteSuccess(const int32_t connId)
  {
    if (const auto entry = m_entries.find(connId); entry != m_entries.end())
    {
      entry->second.failing = false;
    }
  }

  // The due previews whose last run is at least minInterval old, each marked as run now. The rest stay due.
  [[nodiscard]] std::vector<Held> takeDue(const TimePoint now, const std::chrono::duration<float> minInterval)
  {
    std::vector<Held> due;

    for (auto& [connId, entry] : m_entries)
    {
      if (!entry.due || (entry.lastRun && now - *entry.lastRun < minInterval))
      {
        continue;
      }

      entry.due = false;
      entry.lastRun = now;
      due.emplace_back(connId, *entry.request);
    }

    return due;
  }

  // Stops every preview and returns what was held.
  [[nodiscard]] std::vector<Held> endAll()
  {
    std::vector<Held> ended;

    for (auto& [connId, entry] : m_entries)
    {
      if (entry.request)
      {
        ended.emplace_back(connId, *entry.request);
        stop(connId);
      }
    }

    return ended;
  }

private:
  struct Entry {
    std::optional<ScenePreviewRequest> request;
    bool due = false;
    bool failing = false;
    std::optional<TimePoint> lastRun;
  };

  std::map<int32_t, Entry> m_entries;
};

#endif //SCENEPREVIEWREQUESTS_H
