#include "NewUuid.h"
#include <algorithm>
#include <array>
#include <functional>
#include <mutex>
#include <random>

namespace {
  std::mt19937 seededEngine()
  {
    std::random_device device;
    std::array<std::random_device::result_type, std::mt19937::state_size> words{};
    std::ranges::generate(words, std::ref(device));
    std::seed_seq seq(words.begin(), words.end());
    return std::mt19937(seq);
  }
}

uuids::uuid newUuid()
{
  // One engine behind a lock, so no two threads can hold the same sequence.
  static std::mutex mutex;
  static std::mt19937 engine = seededEngine();
  static uuids::uuid_random_generator generator{ engine };

  const std::lock_guard lock(mutex);
  return generator();
}
