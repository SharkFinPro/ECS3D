#include "ObjectJournal.h"
#include <array>
#include <atomic>

namespace {
  struct Ring {
    std::atomic<uint64_t> noteCount{0};
    std::array<std::atomic<const Object*>, objectJournal::capacity> notes{};
  };

  std::array<Ring, 2> g_rings;

  thread_local int t_silences = 0;

  Ring& ringOf(const objectJournal::Topic topic)
  {
    return g_rings[static_cast<std::size_t>(topic)];
  }
}

objectJournal::Silence::Silence()
{
  ++t_silences;
}

objectJournal::Silence::~Silence()
{
  --t_silences;
}

void objectJournal::note(const Object* object, const Topic topic)
{
  if (!object || t_silences > 0)
  {
    return;
  }

  auto& ring = ringOf(topic);
  const uint64_t slot = ring.noteCount.fetch_add(1, std::memory_order_relaxed);
  ring.notes[slot % capacity].store(object, std::memory_order_relaxed);
}

uint64_t objectJournal::position(const Topic topic)
{
  return ringOf(topic).noteCount.load(std::memory_order_relaxed);
}

bool objectJournal::collectSince(const uint64_t since, std::vector<const Object*>& out, const Topic topic)
{
  const uint64_t end = position(topic);
  if (end - since > capacity)
  {
    return false;
  }

  const auto& ring = ringOf(topic);
  for (uint64_t slot = since; slot < end; ++slot)
  {
    out.push_back(ring.notes[slot % capacity].load(std::memory_order_relaxed));
  }

  return true;
}
