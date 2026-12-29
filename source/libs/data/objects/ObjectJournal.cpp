#include "ObjectJournal.h"
#include <array>
#include <atomic>

namespace {
  std::atomic<uint64_t> g_noteCount{0};
  std::array<std::atomic<const Object*>, objectJournal::capacity> g_notes{};
}

void objectJournal::note(const Object* object)
{
  if (!object)
  {
    return;
  }

  const uint64_t slot = g_noteCount.fetch_add(1, std::memory_order_relaxed);
  g_notes[slot % capacity].store(object, std::memory_order_relaxed);
}

uint64_t objectJournal::position()
{
  return g_noteCount.load(std::memory_order_relaxed);
}

bool objectJournal::collectSince(const uint64_t since, std::vector<const Object*>& out)
{
  const uint64_t end = position();
  if (end - since > capacity)
  {
    return false;
  }

  for (uint64_t slot = since; slot < end; ++slot)
  {
    out.push_back(g_notes[slot % capacity].load(std::memory_order_relaxed));
  }

  return true;
}
