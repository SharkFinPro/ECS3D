#ifndef ATLASPAGESCHEDULE_H
#define ATLASPAGESCHEDULE_H

#include <chrono>
#include <cstdint>
#include <map>
#include <optional>

namespace thumbnail
{
  // Which changed page to write next, holding each page to one write per interval.
  class AtlasPageSchedule
  {
  public:
    using TimePoint = std::chrono::steady_clock::time_point;

    explicit AtlasPageSchedule(const std::chrono::milliseconds interval)
      : m_interval(interval)
    {}

    void markDirty(const std::uint32_t page)
    {
      m_pages[page].dirty = true;
    }

    // The changed page that has been allowed the longest, which then counts as written at now.
    [[nodiscard]] std::optional<std::uint32_t> takeDue(const TimePoint now)
    {
      auto best = m_pages.end();
      for (auto page = m_pages.begin(); page != m_pages.end(); ++page)
      {
        if (page->second.dirty && page->second.allowed <= now &&
            (best == m_pages.end() || page->second.allowed < best->second.allowed))
        {
          best = page;
        }
      }

      if (best == m_pages.end())
      {
        return std::nullopt;
      }

      best->second = { false, now + m_interval };
      return best->first;
    }

    // When the next changed page may be written; nullopt when none has changed.
    [[nodiscard]] std::optional<TimePoint> nextDue() const
    {
      std::optional<TimePoint> next;
      for (const auto& [index, page] : m_pages)
      {
        if (page.dirty && (!next || page.allowed < *next))
        {
          next = page.allowed;
        }
      }

      return next;
    }

  private:
    struct Page
    {
      bool dirty = false;
      TimePoint allowed{};
    };

    std::chrono::milliseconds m_interval;
    std::map<std::uint32_t, Page> m_pages;
  };
}

#endif //ATLASPAGESCHEDULE_H
