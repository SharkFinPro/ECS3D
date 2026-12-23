#include "NewUuid.h"
#include "NewUuidSeed.h"
#include <mutex>
#include <random>

uuids::uuid newUuid()
{
  // One engine behind a lock, so no two threads can hold the same sequence.
  static std::mutex mutex;
  static std::random_device device;
  static std::mt19937 engine = seededEngine(device);
  static uuids::uuid_random_generator generator{ engine };

  const std::lock_guard lock(mutex);
  return generator();
}
