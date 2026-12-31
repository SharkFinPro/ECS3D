#include "StoredComponent.h"
#include <functional>
#include <mutex>
#include <unordered_map>

namespace edits {

namespace {
  constexpr const char* meshKey = "mesh";

  // The one copy of each text some StoredComponent still holds.
  [[nodiscard]] std::shared_ptr<const std::string> sharedText(const std::string& text)
  {
    static std::mutex mutex;
    static std::unordered_multimap<std::size_t, std::weak_ptr<const std::string>> texts;

    const std::size_t hash = std::hash<std::string>{}(text);
    const std::scoped_lock lock(mutex);

    const auto [begin, end] = texts.equal_range(hash);
    for (auto it = begin; it != end; ++it)
    {
      if (const auto held = it->second.lock(); held && *held == text)
      {
        return held;
      }
    }

    std::erase_if(texts, [](const auto& entry) { return entry.second.expired(); });

    const auto added = std::make_shared<const std::string>(text);
    texts.emplace(hash, added);

    return added;
  }
}

StoredComponent::StoredComponent(const nlohmann::json& component)
{
  const auto mesh = component.find(meshKey);
  if (mesh == component.end() || !mesh->is_string() || mesh->get_ref<const std::string&>().empty())
  {
    m_fields = component;
    return;
  }

  m_mesh = sharedText(mesh->get_ref<const std::string&>());

  // Copied key by key, so the text is never copied with them.
  m_fields = nlohmann::json::object();
  for (const auto& [key, value] : component.items())
  {
    if (key != meshKey)
    {
      m_fields[key] = value;
    }
  }
}

nlohmann::json StoredComponent::json() const
{
  nlohmann::json component = m_fields;
  if (m_mesh)
  {
    component[meshKey] = *m_mesh;
  }

  return component;
}

}
