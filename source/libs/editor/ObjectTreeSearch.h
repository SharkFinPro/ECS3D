#ifndef OBJECTTREESEARCH_H
#define OBJECTTREESEARCH_H

#include <objects/Object.h>
#include <algorithm>
#include <cctype>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
#include <uuid.h>

namespace objectTreeSearch {
  [[nodiscard]] inline std::string_view trimmed(std::string_view text)
  {
    constexpr auto isSpace = [](const char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; };

    while (!text.empty() && isSpace(text.front()))
    {
      text.remove_prefix(1);
    }

    while (!text.empty() && isSpace(text.back()))
    {
      text.remove_suffix(1);
    }

    return text;
  }

  // ASCII-only case fold, as objectTreeOrder::ciNameLess does.
  [[nodiscard]] inline bool nameContains(const std::string_view name, const std::string_view query)
  {
    const auto sameLetter = [](const char x, const char y) {
      return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
    };

    return query.empty() || std::search(name.begin(), name.end(), query.begin(), query.end(), sameLetter) != name.end();
  }

  // The uuids of the object's parents up to the root, nearest first.
  [[nodiscard]] inline std::vector<uuids::uuid> ancestorsOf(const std::shared_ptr<Object>& object)
  {
    std::vector<uuids::uuid> ancestors;
    for (auto parent = object->getParent(); parent; parent = parent->getParent())
    {
      ancestors.push_back(parent->getUUID());
    }

    return ancestors;
  }

  // Which objects a name search shows: every match and every ancestor of one.
  class ObjectTreeSearch {
  public:
    // Returns whether the trimmed query changed.
    bool setQuery(const std::string_view query)
    {
      const auto next = trimmed(query);
      if (next == m_query)
      {
        return false;
      }

      m_query = next;
      return true;
    }

    [[nodiscard]] bool active() const { return !m_query.empty(); }

    void update(const std::vector<std::shared_ptr<Object>>& roots)
    {
      m_shown.clear();

      if (!active())
      {
        return;
      }

      for (const auto& root : roots)
      {
        collect(root);
      }
    }

    [[nodiscard]] bool isShown(const uuids::uuid& uuid) const { return m_shown.contains(uuid); }

    [[nodiscard]] bool isMatch(const uuids::uuid& uuid) const
    {
      const auto it = m_shown.find(uuid);
      return it != m_shown.end() && it->second;
    }

    [[nodiscard]] bool anyShown() const { return !m_shown.empty(); }

  private:
    bool collect(const std::shared_ptr<Object>& object)
    {
      bool childShown = false;
      for (const auto& child : object->getChildren())
      {
        childShown = collect(child) || childShown;
      }

      const bool match = nameContains(object->getNameView(), m_query);
      if (match || childShown)
      {
        m_shown.emplace(object->getUUID(), match);
      }

      return match || childShown;
    }

    std::string m_query;
    // Each shown object, and whether it is a match itself.
    std::unordered_map<uuids::uuid, bool> m_shown;
  };
}

#endif //OBJECTTREESEARCH_H
