#ifndef SCRIPTTIMES_H
#define SCRIPTTIMES_H

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

// Class names longer than this are cut in what since() returns.
inline constexpr std::size_t maxScriptTimeNameBytes = 64;

struct ScriptClassTime {
  std::string name;
  uint64_t nanos = 0;
  uint64_t calls = 0;
};

// What one reader has already covered of each class's running totals, so readers keep their own intervals.
struct ScriptTimesCursor {
  struct Totals {
    uint64_t nanos = 0;
    uint64_t calls = 0;
  };

  std::vector<Totals> classes;
};

// Running time and call totals per script class. Tick thread only.
class ScriptTimes {
  struct Entry {
    std::string name;
    ScriptTimesCursor::Totals totals;
  };

public:
  using Clock = std::chrono::steady_clock;
  using NowFunction = std::function<Clock::time_point()>;

  // Adds the time from its construction to its destruction, and one call, to its class.
  class Timer {
  public:
    Timer(const ScriptTimes& owner, Entry* entry);
    ~Timer();

    Timer(const Timer&) = delete;
    Timer& operator=(const Timer&) = delete;

  private:
    const ScriptTimes& m_owner;
    Entry* m_entry;
    Clock::time_point m_start;
  };

  explicit ScriptTimes(NowFunction now = &Clock::now);

  // Off until enabled: a disabled Timer reads no clock and records nothing.
  void setEnabled(bool enabled);

  [[nodiscard]] Timer measure(std::string_view className);

  // The classes called since the cursor, slowest first and then by name, at most maxClasses.
  [[nodiscard]] std::vector<ScriptClassTime> since(const ScriptTimesCursor& cursor, std::size_t maxClasses) const;

  // Moves the cursor past everything recorded so far.
  void advance(ScriptTimesCursor& cursor) const;

private:
  struct NameHash {
    using is_transparent = void;

    [[nodiscard]] std::size_t operator()(const std::string_view name) const
    {
      return std::hash<std::string_view>{}(name);
    }
  };

  NowFunction m_now;
  bool m_enabled = false;
  // A deque keeps an Entry in place while later classes are added.
  std::deque<Entry> m_entries;
  std::unordered_map<std::string, std::size_t, NameHash, std::equal_to<>> m_index;

  [[nodiscard]] Entry& entryFor(std::string_view className);
};

#endif //SCRIPTTIMES_H
