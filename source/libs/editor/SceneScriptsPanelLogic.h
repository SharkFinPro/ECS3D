#ifndef SCENESCRIPTSPANELLOGIC_H
#define SCENESCRIPTSPANELLOGIC_H

#include <assets/AssetRegistry.h>
#include <assets/ScriptClassAssets.h>
#include <objects/components/Script.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

// The decisions behind the "Scene Scripts" window, free of ImGui so the suite can test them.
namespace sceneScriptPanel {

  // Script asset classes the scene does not carry yet, sorted and without repeats. A scene holds at most
  // one script per class, and two assets may name the same class.
  [[nodiscard]] inline std::vector<std::string> availableClasses(
    const AssetRegistry& registry, const std::vector<std::shared_ptr<Script>>& attached)
  {
    std::vector<std::string> classes;

    for (const auto& entry : registry.getAssets())
    {
      // A named record rather than a structured binding: clang before 16 cannot capture a binding in a lambda.
      const auto& record = entry.second;

      if (!usableOnScene(record) || record.className.empty())
      {
        continue;
      }

      const bool alreadyAttached = std::ranges::any_of(attached, [&record](const std::shared_ptr<Script>& script) {
        return script->getClassName() == record.className;
      });

      if (!alreadyAttached)
      {
        classes.push_back(record.className);
      }
    }

    std::sort(classes.begin(), classes.end());
    classes.erase(std::unique(classes.begin(), classes.end()), classes.end());

    return classes;
  }

  // The index to send for moving the entry at `index` one place, or nothing at the edge of the list. The
  // index is read against the list with the entry removed (SceneAsset::moveScript), so the neighbor's
  // index is the right target in both directions.
  [[nodiscard]] inline std::optional<std::size_t> reorderTarget(const std::size_t index, const std::size_t count,
                                                                const bool up)
  {
    if (index >= count)
    {
      return std::nullopt;
    }

    if (up)
    {
      return index > 0 ? std::optional(index - 1) : std::nullopt;
    }

    return index + 1 < count ? std::optional(index + 1) : std::nullopt;
  }

  using Clock = std::chrono::steady_clock;
  using NowFunction = std::function<Clock::time_point()>;

  // How long a sent edit is waited on before the panel stops expecting its echo.
  inline constexpr std::chrono::milliseconds defaultPendingTimeout{500};

  // The panel-owned field blobs being edited, by class name. A copy is shown instead of the replicated
  // blob, because setSceneScriptFields carries the whole blob: a second edit built from the stale
  // replicated value before the first one's echo would revert the first. Each change is sent as it is made,
  // so the replicated blob cannot give undo its "before"; the tracker keeps the one the gesture started from.
  // A released copy is kept until the replicated blob equals it, the class goes away, or the timeout passes.
  class FieldEditTracker {
  public:
    using ReplicatedLookup = std::function<const nlohmann::json*(const std::string& className)>;
    using Send = std::pair<std::string, nlohmann::json>;
    // An ImGuiID, 0 for no widget.
    using WidgetId = unsigned int;

    // One ended gesture. before equals after when there is nothing to undo.
    struct Gesture {
      std::string className;
      nlohmann::json before;
      nlohmann::json after;
    };

    struct Update {
      std::vector<Send> sends;
      std::vector<Gesture> finished;
    };

    explicit FieldEditTracker(const std::chrono::milliseconds timeout = defaultPendingTimeout,
                              NowFunction now = &Clock::now)
      : m_timeout(timeout),
        m_now(std::move(now))
    {}

    // The blob to show for the class, nullptr when the replicated one should be shown.
    [[nodiscard]] const nlohmann::json* shown(const std::string& className) const
    {
      const auto it = m_entries.find(className);
      return it == m_entries.end() ? nullptr : &it->second.copy;
    }

    // Records an edit made through a widget, starting a gesture unless the class is already in one.
    void edit(const std::string& className, nlohmann::json fields, const nlohmann::json& replicated,
              const WidgetId widget)
    {
      const auto [it, added] = m_entries.try_emplace(className, Entry{ replicated, replicated, replicated });
      auto& entry = it->second;

      // A released copy is already on its way to the server, so it is what the next gesture starts from.
      if (!added && !entry.held)
      {
        entry.before = entry.copy;
      }

      entry.copy = std::move(fields);
      entry.widget = widget;
      entry.held = true;
    }

    // Returns the copies to send now and the ended gestures, and drops released copies that are echoed,
    // orphaned or timed out. A gesture ends as soon as its widget is no longer the active one, not when nothing
    // is: a button pressed out of a text field acts on release, and must find the gesture already recorded.
    [[nodiscard]] Update poll(const ReplicatedLookup& replicatedFor, const WidgetId activeWidget)
    {
      Update update;

      for (auto it = m_entries.begin(); it != m_entries.end();)
      {
        auto& [className, entry] = *it;
        const nlohmann::json* replicated = replicatedFor(className);

        if (!replicated)
        {
          if (entry.held)
          {
            update.finished.push_back({ className, entry.before, entry.before });
          }

          it = m_entries.erase(it);
          continue;
        }

        if (entry.held)
        {
          if (entry.copy != entry.sent)
          {
            entry.sent = entry.copy;
            update.sends.emplace_back(className, entry.copy);
          }

          if (activeWidget == 0 || activeWidget != entry.widget)
          {
            entry.held = false;
            entry.releasedAt = m_now();
            update.finished.push_back({ className, entry.before, entry.copy });
          }
        }

        if (!entry.held && (entry.copy == *replicated || m_now() - entry.releasedAt >= m_timeout))
        {
          it = m_entries.erase(it);
          continue;
        }

        ++it;
      }

      return update;
    }

    void erase(const std::string& className)
    {
      m_entries.erase(className);
    }

    void clear()
    {
      m_entries.clear();
    }

    [[nodiscard]] bool empty() const
    {
      return m_entries.empty();
    }

  private:
    struct Entry {
      nlohmann::json before;
      nlohmann::json sent;
      nlohmann::json copy;
      WidgetId widget = 0;
      bool held = false;
      Clock::time_point releasedAt{};
    };

    std::chrono::milliseconds m_timeout;
    NowFunction m_now;
    std::unordered_map<std::string, Entry> m_entries;
  };

  // After a structural send (add, remove, reorder) further structural clicks are ignored until the
  // replicated list order changes or the timeout passes: the editor validates and records undo against its
  // replicated view, so a second click inside one round trip would send and record a duplicate.
  class StructuralEditGate {
  public:
    explicit StructuralEditGate(const std::chrono::milliseconds timeout = defaultPendingTimeout,
                                NowFunction now = &Clock::now)
      : m_timeout(timeout),
        m_now(std::move(now))
    {}

    [[nodiscard]] bool blocked(const std::vector<std::string>& currentOrder)
    {
      if (m_pending && (currentOrder != m_orderAtSend || m_now() - m_pendingSince >= m_timeout))
      {
        m_pending = false;
      }

      return m_pending;
    }

    void begin(const std::vector<std::string>& currentOrder)
    {
      m_pending = true;
      m_orderAtSend = currentOrder;
      m_pendingSince = m_now();
    }

    void clear()
    {
      m_pending = false;
    }

  private:
    std::chrono::milliseconds m_timeout;
    NowFunction m_now;
    bool m_pending = false;
    std::vector<std::string> m_orderAtSend;
    Clock::time_point m_pendingSince;
  };
}

#endif //SCENESCRIPTSPANELLOGIC_H
