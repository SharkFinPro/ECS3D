#ifndef NEWUUIDSEED_H
#define NEWUUIDSEED_H

#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <random>

// The engine behind newUuid(): every state word is drawn from the device.
template<typename Device>
[[nodiscard]] std::mt19937 seededEngine(Device& device)
{
  std::array<std::uint32_t, std::mt19937::state_size> words{};
  std::ranges::generate(words, std::ref(device));
  std::seed_seq seq(words.begin(), words.end());
  return std::mt19937(seq);
}

#endif //NEWUUIDSEED_H
