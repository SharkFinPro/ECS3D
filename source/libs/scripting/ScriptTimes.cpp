#include "ScriptTimes.h"
#include <algorithm>
#include <utility>

namespace {
  // Cut on a UTF-8 character boundary.
  std::string boundedName(const std::string& name)
  {
    if (name.size() <= maxScriptTimeNameBytes)
    {
      return name;
    }

    std::size_t length = maxScriptTimeNameBytes;
    while (length > 0 && (static_cast<unsigned char>(name[length]) & 0xC0) == 0x80)
    {
      --length;
    }

    return name.substr(0, length);
  }
}

ScriptTimes::Timer::Timer(const ScriptTimes& owner, Entry* entry)
  : m_owner(owner),
    m_entry(entry)
{
  if (m_entry != nullptr)
  {
    m_start = m_owner.m_now();
  }
}

ScriptTimes::Timer::~Timer()
{
  if (m_entry == nullptr)
  {
    return;
  }

  const auto elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(m_owner.m_now() - m_start).count();
  m_entry->totals.nanos += static_cast<uint64_t>(std::max<int64_t>(elapsed, 0));
  ++m_entry->totals.calls;
}

ScriptTimes::ScriptTimes(NowFunction now)
  : m_now(std::move(now))
{}

void ScriptTimes::setEnabled(const bool enabled)
{
  m_enabled = enabled;
}

ScriptTimes::Timer ScriptTimes::measure(const std::string_view className)
{
  return { *this, m_enabled ? &entryFor(className) : nullptr };
}

ScriptTimes::Entry& ScriptTimes::entryFor(const std::string_view className)
{
  if (const auto found = m_index.find(className); found != m_index.end())
  {
    return m_entries[found->second];
  }

  m_entries.push_back({ std::string(className), {} });
  m_index.emplace(std::string(className), m_entries.size() - 1);

  return m_entries.back();
}

std::vector<ScriptClassTime> ScriptTimes::since(const ScriptTimesCursor& cursor, const std::size_t maxClasses) const
{
  std::vector<ScriptClassTime> times;
  for (std::size_t i = 0; i < m_entries.size(); ++i)
  {
    const auto before = i < cursor.classes.size() ? cursor.classes[i] : ScriptTimesCursor::Totals{};
    const auto& entry = m_entries[i];
    if (entry.totals.calls > before.calls)
    {
      times.push_back({ entry.name, entry.totals.nanos - before.nanos, entry.totals.calls - before.calls });
    }
  }

  std::ranges::sort(times, [](const ScriptClassTime& a, const ScriptClassTime& b)
  {
    return a.nanos != b.nanos ? a.nanos > b.nanos : a.name < b.name;
  });

  times.resize(std::min(times.size(), maxClasses));
  for (auto& time : times)
  {
    time.name = boundedName(time.name);
  }

  return times;
}

void ScriptTimes::advance(ScriptTimesCursor& cursor) const
{
  cursor.classes.resize(m_entries.size());
  for (std::size_t i = 0; i < m_entries.size(); ++i)
  {
    cursor.classes[i] = m_entries[i].totals;
  }
}
