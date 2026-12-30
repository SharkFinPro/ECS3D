#ifndef REFUSALLOG_H
#define REFUSALLOG_H

#include "Log.h"
#include "PrintableText.h"

#include <cstddef>
#include <string>
#include <utility>

// Collects why something a client asked for was refused, for a caller that rate-limits its own log. Holds the
// first reason and a count, so one message with many problems stays one bounded line.
class RefusalLog {
public:
  static constexpr std::size_t maxReasonLength = 200;

  void add(const std::string& reason)
  {
    if (m_count++ == 0)
    {
      m_first = printableText(reason, maxReasonLength);
    }
  }

  [[nodiscard]] bool empty() const
  {
    return m_count == 0;
  }

  // The count leads, so that cutting the line short keeps it.
  [[nodiscard]] std::string combined() const
  {
    return m_count < 2 ? m_first : std::to_string(m_count) + " refusals, the first: " + m_first;
  }

private:
  std::size_t m_count = 0;
  std::string m_first;
};

// Warns, unless the caller asked for the reasons instead.
inline void refuseOrWarn(RefusalLog* refusals, const LogCategory category, std::string reason)
{
  if (refusals)
  {
    refusals->add(reason);
    return;
  }

  Log::warn(category, std::move(reason));
}

#endif //REFUSALLOG_H
