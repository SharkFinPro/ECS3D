#ifndef SHAREDASSETLOADS_H
#define SHAREDASSETLOADS_H

#include <Log.h>
#include <exception>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

// Loads each path once and shares the result. A load that throws (the engine's loaders throw on a
// missing or invalid file rather than returning null) or returns null is logged once and remembered,
// so the disk is not retried every frame. The remembered failures stay queryable through failures().
template <typename T>
class SharedAssetLoads {
public:
  struct Failure {
    std::string key;
    std::string label;
    std::string reason;
  };

  template <typename Loader>
  [[nodiscard]] std::shared_ptr<T> get(const std::string& path, Loader&& loader)
  {
    return get(path, path, std::forward<Loader>(loader));
  }

  // Caches under key but names label in the log, for assets identified by something other than their path.
  template <typename Loader>
  [[nodiscard]] std::shared_ptr<T> get(const std::string& key, const std::string& label, Loader&& loader)
  {
    if (const auto it = m_loads.find(key); it != m_loads.end())
    {
      return it->second;
    }

    std::shared_ptr<T> asset;

    try
    {
      asset = std::forward<Loader>(loader)();
      if (!asset)
      {
        Log::error(LogCategory::assets, "Failed to load '" + label + "'");
        m_failures.insert_or_assign(key, Failure{ key, label, "the loader returned nothing" });
      }
    }
    catch (const std::exception& e)
    {
      Log::error(LogCategory::assets, "Failed to load '" + label + "': " + e.what());
      m_failures.insert_or_assign(key, Failure{ key, label, e.what() });
    }

    m_loads.emplace(key, asset);

    return asset;
  }

  // Whether get() was asked for key, loaded or failed.
  [[nodiscard]] bool has(const std::string& key) const
  {
    return m_loads.contains(key);
  }

  // What get() would return for key if it has been asked for, without loading it.
  [[nodiscard]] std::shared_ptr<T> find(const std::string& key) const
  {
    const auto it = m_loads.find(key);
    return it == m_loads.end() ? nullptr : it->second;
  }

  // Every load that failed and has not been forgotten, in no particular order.
  [[nodiscard]] std::vector<Failure> failures() const
  {
    std::vector<Failure> result;
    result.reserve(m_failures.size());
    for (const auto& entry : m_failures)
    {
      result.push_back(entry.second);
    }

    return result;
  }

  // Hands every loaded asset to release, then forgets all loads (failed ones included, so they are retried).
  template <typename Release>
  void drain(Release&& release)
  {
    for (auto& entry : m_loads)
    {
      if (entry.second)
      {
        release(std::move(entry.second));
      }
    }

    m_loads.clear();
    m_failures.clear();
  }

private:
  std::unordered_map<std::string, std::shared_ptr<T>> m_loads;
  std::unordered_map<std::string, Failure> m_failures;
};

#endif //SHAREDASSETLOADS_H
